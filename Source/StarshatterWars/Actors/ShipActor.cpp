
/*
    Project Starshatter Wars
    Fractal Dev Studios
    Copyright 2025-2026. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         ShipActor.cpp
    AUTHOR:       Carlos Bott

    ORIGINAL AUTHOR AND STUDIO
    =========================
    John DiCamillo / Destroyer Studios LLC

    OVERVIEW
    ========
    Implementation of ShipActor with Blueprint visual
    support and common ship attachment points.

    Most components are structural placeholders for now
    and may not yet drive gameplay systems.
*/

#include "ShipActor.h"
#include "ConvexVolume.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "SceneView.h"
#include "Misc/PackageName.h"
#include "NativeShipGeometry.h"
#include "CollisionQueryParams.h"
#include "Engine/HitResult.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/IConsoleManager.h"

#include "SpaceDustComponent.h"
#include "ShipProbeComponent.h"
#include "ShipDecoyComponent.h"
#include "BoltWeaponActor.h"
#include "TurretBaseComponent.h"
#include "TurretBaseCatalog.h"
#include "FighterActor.h"
#include "FighterExhaustTuning.h"
#include "DriveGlow.h"
#include "EnginePlumeTuning.h"
#include "ShipDesignRegistry.h"
#include "CombatGroup.h"
#include "SimElement.h"
#include "SimRegion.h"
#include "WaypointArrival.h"
#include "Components/SceneComponent.h"
#include "Components/ChildActorComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"

#include "UObject/ConstructorHelpers.h"
#include "UObject/UObjectGlobals.h"

#include "Components/AudioComponent.h"
#include "Sound/SoundCue.h"

#include "Drive.h"
#include "Ship.h"
#include "Weapon.h"
#include "WeaponGroup.h"
#include "ShipWeaponMountComponent.h"
#include "WeaponBlueprintResolver.h"
#include "WeaponDesignRegistry.h"
#include "ShipDesign.h"
#include "Thruster.h"
#include "Sim.h"
#include "FlightDeck.h"
#include "FlightFacilityCatalog.h"
#include "StarshatterAudioSubsystem.h"

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Engine/World.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"

#include "NiagaraComponent.h"
#include "Misc/LargeWorldRenderPosition.h"
#include "NiagaraSystem.h"
#include "NiagaraFunctionLibrary.h"
#include "GameStructs_System.h"

#include "SSWRuntimeSubsystem.h"
#include "Engine/GameInstance.h"

#include "NavLight.h"
#include "ShipUtils.h"


// Toggle only redundant presentation uploads for controlled same-scene A/B captures.
// Both paths consume the identical simulation values and authored Niagara assets.
static TAutoConsoleVariable<int32> CVarCullInactiveRegionPresentation(
    TEXT("ssw.Presentation.CullInactiveRegion"), 1,
    TEXT("Suspend ship presentation in inactive mission regions while the native simulation continues."));

static TAutoConsoleVariable<int32> CVarCacheEngineParameters(
    TEXT("ssw.VFX.CacheEngineParameters"), 1,
    TEXT("Cache unchanged main-engine Niagara parameters. 0 restores per-frame uploads for profiling."),
    ECVF_Default);

static TAutoConsoleVariable<int32> CVarCullDistantRCS(
    TEXT("ssw.VFX.CullDistantRCS"), 0,
    TEXT("Skip distant non-player maneuvering exhaust. Main exhaust and navigation lights are unaffected."),
    ECVF_Default);

template<typename T>
static void ClearComponentArray(TArray<TObjectPtr<T>>& Components)
{
    for (TObjectPtr<T>& Comp : Components)
    {
        if (Comp)
        {
            Comp->DestroyComponent();
        }
    }

    Components.Empty();
}

template<typename T>
static void ClearComponentArray(TArray<T*>& Components)
{
    for (T* Comp : Components)
    {
        if (Comp)
        {
            Comp->DestroyComponent();
        }
    }

    Components.Empty();
}

static void ClearPointLights(TArray<TObjectPtr<UPointLightComponent>>& Lights)
{
    for (TObjectPtr<UPointLightComponent>& L : Lights)
    {
        if (L)
        {
            L->DestroyComponent();
        }
    }
    Lights.Empty();
}

static float RunningLightBulbGlow(float Intensity, float Multiplier)
{
    const float Scaled = Intensity * Multiplier;
    return Scaled > 0.0f ? FMath::Clamp(Scaled * .0016f, .8f, 2.4f) : 0.0f;
}

static FRotator ConvertLegacyPortRotation(
    const FRotator& LegacyRot)
{
    return LegacyRot;
}


static FVector ConvertLegacyPortLocation(const FVector& LegacyLoc)
{
    // Legacy local: X=right, Y=up, Z=forward
    // UE local:     X=forward, Y=right, Z=up
    return FVector(
        LegacyLoc.Z,
        LegacyLoc.X,
        LegacyLoc.Y);
}

AShipActor::AShipActor()
{
    PrimaryActorTick.bCanEverTick = true;


    static ConstructorHelpers::FObjectFinder<USoundCue> EngineCueObj(
        TEXT("/Game/Audio/Sounds/SC_Engine.SC_Engine"));

    if (EngineCueObj.Succeeded())
    {
        EngineSoundCue = EngineCueObj.Object;
    }

    static ConstructorHelpers::FObjectFinder<USoundCue> BurnerCueObj(
        TEXT("/Game/Audio/Sounds/SC_Burner.SC_Burner"));

    if (BurnerCueObj.Succeeded())
    {
        BurnerSoundCue = BurnerCueObj.Object;
    }

    static ConstructorHelpers::FObjectFinder<USoundCue> RumbleCueObj(
        TEXT("/Game/Audio/Sounds/SC_Ramble.SC_Ramble"));

    if (RumbleCueObj.Succeeded())
    {
        RumbleSoundCue = RumbleCueObj.Object;
    }

    ProbeComponent = CreateDefaultSubobject<UShipProbeComponent>(TEXT("ProbeComponent"));
    DecoyComponent = CreateDefaultSubobject<UShipDecoyComponent>(TEXT("DecoyComponent"));
    ShipRoot = CreateDefaultSubobject<USceneComponent>(TEXT("ShipRoot"));
    SetRootComponent(ShipRoot);

    VisualRoot = CreateDefaultSubobject<USceneComponent>(TEXT("VisualRoot"));
    VisualRoot->SetupAttachment(ShipRoot);
    VisualRoot->SetRelativeRotation(FRotator(0.0f, 90.0f, 0.0f));

    PointRoot = CreateDefaultSubobject<USceneComponent>(TEXT("PointRoot"));
    PointRoot->SetupAttachment(ShipRoot);

    WeaponHardpointRoot = CreateDefaultSubobject<USceneComponent>(TEXT("WeaponHardpointRoot"));
    WeaponHardpointRoot->SetupAttachment(PointRoot);
    TurretMountRoot = CreateDefaultSubobject<USceneComponent>(TEXT("TurretMountRoot"));
    TurretMountRoot->SetupAttachment(PointRoot);

    LightRoot = CreateDefaultSubobject<USceneComponent>(TEXT("LightRoot"));
    LightRoot->SetupAttachment(ShipRoot);

    HullMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("HullMesh"));
    HullMesh->SetupAttachment(VisualRoot);
    HullMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    HullMesh->SetGenerateOverlapEvents(false);
    HullMesh->SetMobility(EComponentMobility::Movable);

    VFXRoot = CreateDefaultSubobject<USceneComponent>(TEXT("VFXRoot"));
    VFXRoot->SetupAttachment(ShipRoot);
    SpaceDust=CreateDefaultSubobject<USpaceDustComponent>(TEXT("SpaceDust"));
    SpaceDust->SetupAttachment(ShipRoot);
    VFXRoot->SetRelativeRotation(FRotator::ZeroRotator);

    FocusPoint = CreateDefaultSubobject<USceneComponent>(TEXT("FocusPoint"));
    FocusPoint->SetupAttachment(PointRoot);

    BridgePoint = CreateDefaultSubobject<USceneComponent>(TEXT("BridgePoint"));
    BridgePoint->SetupAttachment(PointRoot);

    ChasePoint = CreateDefaultSubobject<USceneComponent>(TEXT("ChasePoint"));
    ChasePoint->SetupAttachment(PointRoot);

    DriveCenterPoint = CreateDefaultSubobject<USceneComponent>(TEXT("DriveCenterPoint"));
    DriveCenterPoint->SetupAttachment(PointRoot);

    QuantumPoint = CreateDefaultSubobject<USceneComponent>(TEXT("QuantumPoint"));
    QuantumPoint->SetupAttachment(PointRoot);

    ShieldPoint = CreateDefaultSubobject<USceneComponent>(TEXT("ShieldPoint"));
    ShieldPoint->SetupAttachment(PointRoot);

    SensorPoint = CreateDefaultSubobject<USceneComponent>(TEXT("SensorPoint"));
    SensorPoint->SetupAttachment(PointRoot);

    NavPoint = CreateDefaultSubobject<USceneComponent>(TEXT("NavPoint"));
    NavPoint->SetupAttachment(PointRoot);

    ComputerPointA = CreateDefaultSubobject<USceneComponent>(TEXT("ComputerPointA"));
    ComputerPointA->SetupAttachment(PointRoot);

    ComputerPointB = CreateDefaultSubobject<USceneComponent>(TEXT("ComputerPointB"));
    ComputerPointB->SetupAttachment(PointRoot);

    ReactorPoint = CreateDefaultSubobject<USceneComponent>(TEXT("ReactorPoint"));
    ReactorPoint->SetupAttachment(PointRoot);

    VisualActor = nullptr;

    FocusPointOffset = FVector(0.0f, 0.0f, 50.0f);
    BridgePointOffset = FVector(0.0f, 200.0f, 30.0f);
    ChasePointOffset = FVector(0.0f, -1000.0f, 200.0f);

    DriveCenterPointOffset = FVector::ZeroVector;
    QuantumPointOffset = FVector::ZeroVector;
    ShieldPointOffset = FVector::ZeroVector;
    SensorPointOffset = FVector::ZeroVector;
    NavPointOffset = FVector::ZeroVector;
    ComputerPointAOffset = FVector::ZeroVector;
    ComputerPointBOffset = FVector::ZeroVector;
    ReactorPointOffset = FVector::ZeroVector;

    NumMainEnginePoints = 0;
    NumThrusterPoints = 0;
    NumWeaponMountPoints = 0;
    NumTurretBasePoints = 0;
    NumDockPoints = 0;
    NumLandingPoints = 0;

    MainEngineSpread = 120.0f;
    ThrusterSpread = 80.0f;

    MainEngineX = -250.0f;
    ThrusterX = -180.0f;

    bAutoRebuildGeneratedComponents = true;
    bRebuildOnConstruction = true;

    bEnableNavLights = true;
    NavLightIntensityMultiplier = 1.0f;
    NavLightRadiusMultiplier = 1.0f;

    FocusPoint->SetRelativeLocation(FocusPointOffset);
    BridgePoint->SetRelativeLocation(BridgePointOffset);
    ChasePoint->SetRelativeLocation(ChasePointOffset);

    DriveCenterPoint->SetRelativeLocation(DriveCenterPointOffset);
    QuantumPoint->SetRelativeLocation(QuantumPointOffset);
    ShieldPoint->SetRelativeLocation(ShieldPointOffset);
    SensorPoint->SetRelativeLocation(SensorPointOffset);
    NavPoint->SetRelativeLocation(NavPointOffset);
    ComputerPointA->SetRelativeLocation(ComputerPointAOffset);
    ComputerPointB->SetRelativeLocation(ComputerPointBOffset);
    ReactorPoint->SetRelativeLocation(ReactorPointOffset);

    /*
     * Default fallback nav lights.
     * These are generic and can be overridden per ship.
     */
    {
        FShipNavLightDef Port;
        Port.LocalOffset = FVector(0.0f, -100.0f, 20.0f);
        Port.LocalRotation = FRotator::ZeroRotator;
        Port.Color = FLinearColor::Red;
        Port.Intensity = 3000.0f;
        Port.Radius = 300.0f;
        Port.Mode = EShipNavLightMode::Steady;
        Port.BlinkInterval = 1.0f;
        Port.PhaseOffset = 0.0f;
        NavLightDefs.Add(Port);

        FShipNavLightDef Starboard;
        Starboard.LocalOffset = FVector(0.0f, 100.0f, 20.0f);
        Starboard.LocalRotation = FRotator::ZeroRotator;
        Starboard.Color = FLinearColor::Green;
        Starboard.Intensity = 3000.0f;
        Starboard.Radius = 300.0f;
        Starboard.Mode = EShipNavLightMode::Steady;
        Starboard.BlinkInterval = 1.0f;
        Starboard.PhaseOffset = 0.0f;
        NavLightDefs.Add(Starboard);

        FShipNavLightDef Dorsal;
        Dorsal.LocalOffset = FVector(-40.0f, 0.0f, 60.0f);
        Dorsal.LocalRotation = FRotator::ZeroRotator;
        Dorsal.Color = FLinearColor::White;
        Dorsal.Intensity = 2500.0f;
        Dorsal.Radius = 250.0f;
        Dorsal.Mode = EShipNavLightMode::Steady;
        Dorsal.BlinkInterval = 1.0f;
        Dorsal.PhaseOffset = 0.0f;
        NavLightDefs.Add(Dorsal);

        FShipNavLightDef Ventral;
        Ventral.LocalOffset = FVector(-40.0f, 0.0f, -60.0f);
        Ventral.LocalRotation = FRotator::ZeroRotator;
        Ventral.Color = FLinearColor(0.6f, 0.6f, 1.0f);
        Ventral.Intensity = 2000.0f;
        Ventral.Radius = 250.0f;
        Ventral.Mode = EShipNavLightMode::Steady;
        Ventral.BlinkInterval = 1.0f;
        Ventral.PhaseOffset = 0.0f;
        NavLightDefs.Add(Ventral);
    }

    SetThrustersActive(false);
}

USceneComponent* AShipActor::CreateNativeWeaponPoint(const FName& Name)
{
    UShipWeaponMountComponent* Point = CreateDefaultSubobject<UShipWeaponMountComponent>(Name);
    Point->SetupAttachment(WeaponHardpointRoot);
    NativeWeaponHardpoints.Add(Point);
    AuthoredWeaponPointComponents.Add(Point);
    return Point;
}

USceneComponent* AShipActor::CreateNativeTurretPoint(const FName& Name)
{
    UTurretBaseComponent* Point = CreateDefaultSubobject<UTurretBaseComponent>(Name);
    Point->SetupAttachment(TurretMountRoot);
    Point->bEditableWhenInherited = true;
    AuthoredTurretPointComponents.Add(Point);
    NativeTurretMounts.Add(Point);
    return Point;
}

void AShipActor::InitializeNativeAuthoredAttachments(FName FighterDef)
{
    TArray<FNativeWeaponMountDef> FighterMounts;
    if (!FighterDef.IsNone())
    {
        ShipWeaponMountCatalog::Get(FighterDef, FighterMounts);
        checkf(FighterMounts.Num() == WeaponMountPointDefs.Num(), TEXT("Ship weapon catalog mismatch: %s"), *FighterDef.ToString());
        HullWeaponRoot = CreateDefaultSubobject<USceneComponent>(TEXT("HullWeaponRoot"));
        HullWeaponRoot->SetupAttachment(PointRoot);
    }
    int32 HullIndex = 0;
    for (int32 Index = 0; Index < WeaponMountPointDefs.Num(); ++Index)
    {
        const FNativeWeaponMountDef* Definition = FighterMounts.IsValidIndex(Index) ? &FighterMounts[Index] : nullptr;
        // Keep existing loadout component names so their BP overrides retain their identity.
        const FName ComponentName = Definition && !Definition->bLoadout
            ? FName(*FString::Printf(TEXT("HullWeapon_%02d"), ++HullIndex))
            : FName(*FString::Printf(TEXT("WeaponHardpoint_%02d"), Index + 1));
        UShipWeaponMountComponent* Mount = CastChecked<UShipWeaponMountComponent>(CreateNativeWeaponPoint(ComponentName));
        if (Definition)
        {
            Mount->StationName = Definition->Name;
            Mount->bLoadoutHardpoint = Definition->bLoadout;
            Mount->AllowedWeaponTypes = Definition->Types;
            if(!Definition->bLoadout && Definition->Types.Num())Mount->ConfigureTurretVisual(Definition->Types[0]);
            if (!Definition->bLoadout && Definition->Types.Num())
                Mount->ConfigureProjectileBlueprint(ABoltWeaponActor::BlueprintPathForWeapon(Definition->Types[0].ToString()));
            Mount->LegacyLocation = Definition->Location;
            Mount->LegacyMuzzle = Definition->Muzzle;
            Mount->LegacyMuzzles = Definition->Muzzles;
            if (!Definition->bLoadout)
            {
                for (int32 BarrelIndex = 0; BarrelIndex < Definition->BarrelOffsets.Num(); ++BarrelIndex)
                {
                    const FName BarrelName(*FString::Printf(TEXT("%s_Barrel_%02d"), *ComponentName.ToString(), BarrelIndex + 1));
                    UChildActorComponent* Barrel = CreateDefaultSubobject<UChildActorComponent>(BarrelName);
                    Barrel->bEditableWhenInherited = true;
                    Barrel->SetMobility(EComponentMobility::Movable);
                    Barrel->SetupAttachment(Mount);
                    Barrel->SetRelativeLocation(Definition->BarrelOffsets[BarrelIndex]);
                    Mount->BarrelComponents.Add(Barrel);
                }
            }
            if (Definition->bLoadout) LoadoutHardpoints.Add(Mount);
            else
            {
                Mount->SetupAttachment(HullWeaponRoot);
                HullWeaponMounts.Add(Mount);
            }
        }
    }
    TSet<int32> MatchedWeapons;
    for (int32 Index = 0; Index < TurretBasePointDefs.Num(); ++Index)
    {
        auto* Base=CastChecked<UTurretBaseComponent>(CreateNativeTurretPoint(FName(*FString::Printf(TEXT("TurretMount_%02d"), Index + 1))));
        for(int32 W=0;W<FighterMounts.Num() && W<WeaponMountPointDefs.Num();++W)
        {
            if(MatchedWeapons.Contains(W) || FighterMounts[W].bLoadout || !FighterMounts[W].Types.Num())continue;
            if(!TurretBasePointDefs[Index].LocalOffset.Equals(WeaponMountPointDefs[W].LocalOffset,.001))continue;
            Base->SourceWeaponIndex=W;Base->Configure(FighterMounts[W].Types[0]);MatchedWeapons.Add(W);break;
        }
    }
    // Some older definitions omitted separate base points. A weapon with a
    // turret_base still gets a native base at its existing weapon mount pose.
    for(int32 W=0;W<FighterMounts.Num() && W<WeaponMountPointDefs.Num();++W)
    {
        if(MatchedWeapons.Contains(W) || FighterMounts[W].bLoadout || !FighterMounts[W].Types.Num())continue;
        FString Model;float Scale;TurretBaseCatalog::Definition(FighterMounts[W].Types[0],Model,Scale);
        if(Model.IsEmpty())continue;
        FShipPointDef Def=WeaponMountPointDefs[W];Def.PointName=FName(*(Def.PointName.ToString()+TEXT("_Base")));
        TurretBasePointDefs.Add(Def);
        const int32 BaseIndex=AuthoredTurretPointComponents.Num();
        auto* Base=CastChecked<UTurretBaseComponent>(CreateNativeTurretPoint(FName(*FString::Printf(TEXT("TurretMount_%02d"),BaseIndex+1))));
        Base->SourceWeaponIndex=W;Base->Configure(FighterMounts[W].Types[0]);
    }
    SyncShipAttachmentCounts();
    SyncNativeAuthoredPoints();
}

void AShipActor::SyncNativeAuthoredPoints()
{
    // Derived legacy constructors can reset their point-definition arrays.
    // Retain native bases synthesized from Wep.def after those resets.
    while(TurretBasePointDefs.Num()<AuthoredTurretPointComponents.Num())
    {
        const int32 Index=TurretBasePointDefs.Num();
        const auto* Base=Cast<UTurretBaseComponent>(AuthoredTurretPointComponents[Index].Get());
        FShipPointDef Def;
        if(Base && WeaponMountPointDefs.IsValidIndex(Base->SourceWeaponIndex))Def=WeaponMountPointDefs[Base->SourceWeaponIndex];
        else if(AuthoredTurretPointComponents[Index]){
            Def.LocalOffset=AuthoredTurretPointComponents[Index]->GetRelativeLocation();
            Def.LocalRotation=AuthoredTurretPointComponents[Index]->GetRelativeRotation();
        }
        Def.PointName=AuthoredTurretPointComponents[Index]?AuthoredTurretPointComponents[Index]->GetFName():NAME_None;
        TurretBasePointDefs.Add(Def);
    }
    SyncShipAttachmentCounts();
    SyncBlueprintActorSlots();
    for (int32 i = 0; i < AuthoredWeaponPointComponents.Num() && i < WeaponMountPointDefs.Num(); ++i)
    {
        if (USceneComponent* Point = AuthoredWeaponPointComponents[i].Get())
        {
            Point->SetRelativeLocation(WeaponMountPointDefs[i].LocalOffset);
            Point->SetRelativeRotation(WeaponMountPointDefs[i].LocalRotation);
        }
    }
    for (int32 i = 0; i < AuthoredTurretPointComponents.Num() && i < TurretBasePointDefs.Num(); ++i)
    {
        if (USceneComponent* Point = AuthoredTurretPointComponents[i].Get())
        {
            Point->SetRelativeLocation(TurretBasePointDefs[i].LocalOffset);
            Point->SetRelativeRotation(TurretBasePointDefs[i].LocalRotation);
        }
    }
}

void AShipActor::SyncBlueprintActorSlots()
{
    // Mount components are created from exact authored definitions, never a fixed capacity.
    // Preserve Blueprint component-level child class when no class override is configured.
    for (int32 Index = 0; Index < AuthoredWeaponPointComponents.Num(); ++Index)
    {
        if (UChildActorComponent* Slot = Cast<UChildActorComponent>(AuthoredWeaponPointComponents[Index].Get()))
        {
            if (WeaponBlueprintClasses.IsValidIndex(Index) && WeaponBlueprintClasses[Index])
                Slot->SetChildActorClass(WeaponBlueprintClasses[Index]);
        }
    }
    // Role-specific overrides take precedence over the compatible combined array.
    auto ApplyRoleClasses = [](const TArray<TObjectPtr<USceneComponent>>& Mounts, const TArray<TSubclassOf<AActor>>& Classes)
    {
        for (int32 Index = 0; Index < Mounts.Num(); ++Index)
            if (UChildActorComponent* Slot = Cast<UChildActorComponent>(Mounts[Index].Get()))
                if (Classes.IsValidIndex(Index) && Classes[Index] && Slot->GetChildActorClass() != Classes[Index])
                    Slot->SetChildActorClass(Classes[Index]);
    };
    ApplyRoleClasses(HullWeaponMounts, HullWeaponBlueprintClasses);
    ApplyRoleClasses(LoadoutHardpoints, LoadoutHardpointBlueprintClasses);
    for (int32 Index = 0; Index < AuthoredTurretPointComponents.Num(); ++Index)
    {
        if (UChildActorComponent* Slot = Cast<UChildActorComponent>(AuthoredTurretPointComponents[Index].Get()))
        {
            if (TurretBlueprintClasses.IsValidIndex(Index) && TurretBlueprintClasses[Index])
                Slot->SetChildActorClass(TurretBlueprintClasses[Index]);
        }
    }
}

void AShipActor::EnsureHullAttachmentHierarchy()
{
    // Mount coordinates are authored in the common ship frame. Retain that
    // frame while repairing Blueprint parenting/absolute-transform overrides.
    auto Bind = [](USceneComponent* Part, USceneComponent* Parent)
    {
        if (!Part || !Parent || Part == Parent) return;
        if (Part->GetAttachParent() != Parent)
            Part->AttachToComponent(Parent, FAttachmentTransformRules::KeepRelativeTransform);
        Part->SetAbsolute(false, false, false);
    };
    Bind(VisualRoot, ShipRoot);
    Bind(HullMesh, VisualRoot);
    Bind(PointRoot, ShipRoot);
    Bind(LightRoot, ShipRoot);
    Bind(VFXRoot, ShipRoot);
    Bind(WeaponHardpointRoot, PointRoot);
    Bind(TurretMountRoot, PointRoot);
}

namespace
{
    UStaticMeshComponent* MountFleetExteriorMesh(AShipActor& Ship, UStaticMeshComponent& Hull,
        FName Tag, const FString& Package)
    {
        auto* Component = Ship.FindComponentByTag<UStaticMeshComponent>(Tag);
        const FString AssetName = FPackageName::GetShortName(Package);
        UStaticMesh* Mesh = FPackageName::DoesPackageExist(Package)
            ? LoadObject<UStaticMesh>(nullptr, *(Package + TEXT(".") + AssetName)) : nullptr;
        if (!Mesh)
        {
            if (Component) Component->SetStaticMesh(nullptr);
            return nullptr;
        }
        if (!Component)
        {
            Component = NewObject<UStaticMeshComponent>(&Ship, NAME_None, RF_Transient);
            Component->ComponentTags.Add(Tag);
            Component->SetMobility(EComponentMobility::Movable);
            Component->SetupAttachment(&Hull);
            Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Component->SetGenerateOverlapEvents(false);
            Component->SetCanEverAffectNavigation(false);
            Component->SetCastShadow(false);
            Ship.AddInstanceComponent(Component);
            Component->RegisterComponent();
        }
        if (Component->GetStaticMesh() != Mesh)
            Component->SetStaticMesh(Mesh);
        return Component;
    }

    void ApplyFleetRoleMarkings(UStaticMeshComponent& Hull, const ShipDesign* Design, const char* Registry)
    {
        // Material primitive data 0–1 is reserved for damage and wear seed.
        constexpr int32 FleetRolePaintIndex = 12;
        const FString Name = Design ? UTF8_TO_TCHAR(Design->name) : TEXT("");
        const FString Pennant = Registry ? UTF8_TO_TCHAR(Registry) : TEXT("");
        FVector4 RolePaint(0., 0., 0., 0.);
        if (Name == TEXT("BerentsMedical") || Name == TEXT("BaikalMedical"))
            RolePaint = FVector4(.42, .014, .025, 1.);
        else if (Name == TEXT("Praesidium"))
            RolePaint = FVector4(.36, .045, .018, 1.);
        else if (Name == TEXT("Ironwatch"))
            RolePaint = FVector4(.18, .21, .09, 1.);
        else if (Name == TEXT("Aegis"))
            RolePaint = FVector4(.04, .15, .42, 1.);
        else if (Name == TEXT("SpectreEW") || Name == TEXT("VolnarisEW"))
            RolePaint = FVector4(.011, .21, .205, 1.);
        else if (Pennant.StartsWith(TEXT("AR-")))
            RolePaint = FVector4(.31, .105, .029, 1.);
        else if (Pennant.StartsWith(TEXT("AO-")) || Name == TEXT("TankerA") || Name == TEXT("TankerB"))
            RolePaint = FVector4(.44, .245, .042, 1.);
        else if (Pennant.StartsWith(TEXT("AF-")))
            RolePaint = FVector4(.175, .073, .029, 1.);
        Hull.SetCustomPrimitiveDataVector4(FleetRolePaintIndex, RolePaint);
    }

    void ApplyFleetFactionInsignia(AShipActor& Ship, UStaticMeshComponent& Emblem)
    {
        const ShipDesign* Design = Ship.GetRuntimeShip() ? Ship.GetRuntimeShip()->Design() : nullptr;
        const FShipDesign* Row = Design ? ShipDesignRegistry::Find(Design->name) : nullptr;
        const TCHAR* Faction = nullptr;
        if (const auto* Runtime = Ship.GetRuntimeShip(); Runtime && Runtime->GetElement())
            if (const auto* Group = Runtime->GetElement()->GetCombatGroup())
                switch (Group->GetEmpire())
                {
                case EEMPIRE_NAME::Terellian: Faction = TEXT("Terellian"); break;
                case EEMPIRE_NAME::Marakan: Faction = TEXT("Marakan"); break;
                case EEMPIRE_NAME::Dantari: Faction = TEXT("Dantari"); break;
                default: Emblem.SetVisibility(false); return;
                }
        if (!Faction && Row)
            switch (Row->ShipEmpire)
            {
            case EShipEmpire::Terellian: Faction = TEXT("Terellian"); break;
            case EShipEmpire::Marakan: Faction = TEXT("Marakan"); break;
            case EShipEmpire::Dantari: Faction = TEXT("Dantari"); break;
            default: break;
            }
        Emblem.SetVisibility(true);
        if (!Faction)
        {
            Emblem.SetMaterial(0, nullptr);
            return;
        }
        const FString Name = FString::Printf(TEXT("M_Fleet%sInsignia"), Faction);
        if (auto* Material = LoadObject<UMaterialInterface>(nullptr,
            *FString::Printf(TEXT("/Game/Models/FleetFinish/Insignia/%s.%s"), *Name, *Name),
            nullptr, LOAD_NoWarn | LOAD_Quiet))
            Emblem.SetMaterial(0, Material);
    }

    void RefreshFleetExterior(AShipActor& Ship)
    {
        static const FName CargoFacilitiesTag(TEXT("FleetCargoFacilities"));
        static const FName GlazingTag(TEXT("FleetExteriorGlazing"));
        static const FName EmblemTag(TEXT("FleetFactionInsignia"));
        auto* Hull = Ship.HullMesh;
        const UStaticMesh* HullAsset = Hull ? Hull->GetStaticMesh().Get() : nullptr;
        if (!HullAsset || Ship.GetNetMode() == NM_DedicatedServer)
            return;
        const FString HullPackage = HullAsset->GetOutermost()->GetName();
        constexpr const TCHAR* ModelsPrefix = TEXT("/Game/Models/");
        FString Family;
        if (!HullPackage.StartsWith(ModelsPrefix) ||
            !HullPackage.Mid(FCString::Strlen(ModelsPrefix)).Split(TEXT("/"), &Family, nullptr))
            return;
        // The cargo Blueprints can share a preview hull. Use the measured design
        // hull in flight so the opening matches the simulation's bay coordinates.
        if (const auto* Runtime = Ship.GetRuntimeShip(); Runtime && Runtime->Design())
        {
            const FName Design(UTF8_TO_TCHAR(Runtime->Design()->name));
            if (Design == TEXT("IM2800"))
                Family = TEXT("IM2800");
            else if (Design == TEXT("IM3500") || Design == TEXT("Rockhopper"))
                Family = TEXT("IM3500");
        }
        // The derived shell keeps the original material slots and models the bay opening.
        // Replace the shell and attach the sealed liner together.
        const FString BayHullName = FString::Printf(TEXT("SM_%s_ShuttleBayHull"), *Family);
        const FString BayHullPackage = FString::Printf(TEXT("/Game/Models/%s/ShuttleBay/%s"), *Family, *BayHullName);
        if (HullAsset->GetFName() != FName(*BayHullName) && FPackageName::DoesPackageExist(BayHullPackage))
            if (auto* BayHull = LoadObject<UStaticMesh>(nullptr, *(BayHullPackage + TEXT(".") + BayHullName)))
                Hull->SetStaticMesh(BayHull);
        if (Hull->GetStaticMesh()->GetFName() == FName(*BayHullName))
        {
            auto* Facilities = MountFleetExteriorMesh(Ship, *Hull, CargoFacilitiesTag,
                FString::Printf(TEXT("/Game/Models/FleetFinish/CargoFacilities/SM_%s_CargoFacilities"), *Family));
            const auto* Runtime = Ship.GetRuntimeShip();
            const FName Key = Runtime && Runtime->Design()
                ? FName(UTF8_TO_TCHAR(Runtime->Design()->name)) : FName(*Family);
            FShipFlightDeck Bay;
            if (Facilities && FlightFacilityCatalog::ResolveShuttleBay(Key, Bay))
                if (auto* Panel = MountFleetExteriorMesh(Ship, *Hull, TEXT("FleetShuttleBayDoor"),
                    TEXT("/Game/Models/Orion/Bulkhead/SM_Orion_BayDoor_PositiveX")))
                    Ship.FitFleetShuttleBayDoor(*Facilities, *Panel, Bay.BoundingBox.Y);
        }
        if (Family == TEXT("IM3500")) Family = TEXT("CargoA");
        else if (Family == TEXT("IM4300")) Family = TEXT("CargoB");
        else if (Family == TEXT("IM2800")) Family = TEXT("CargoC");

        MountFleetExteriorMesh(Ship, *Hull, GlazingTag,
            FString::Printf(TEXT("/Game/Models/FleetFinish/Windows/SM_%s_ExteriorWindows"), *Family));
        if (auto* Emblem = MountFleetExteriorMesh(Ship, *Hull, EmblemTag,
            FString::Printf(TEXT("/Game/Models/FleetFinish/Insignia/SM_%s_FactionInsignia"), *Family)))
            ApplyFleetFactionInsignia(Ship, *Emblem);
    }
}

#include "Misc/ConfigCacheIni.h"

#include "FighterPaint.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"

namespace FighterPaint
{
    constexpr const TCHAR* Section = TEXT("Starshatter.FighterPaint");
    constexpr int32 HullSlot = 16;
    constexpr int32 MarkingSlot = 20;

    FString Family(const AShipActor& Actor)
    {
        const auto* Mesh = Actor.HullMesh ? Actor.HullMesh->GetStaticMesh().Get() : nullptr;
        if (!Mesh) return {};
        const FString Package = Mesh->GetOutermost()->GetName();
        for (const TCHAR* Name : {TEXT("Falcon"), TEXT("Eagle"), TEXT("Stormhawk"), TEXT("Thunderbolt"),
                                  TEXT("Zodiac"), TEXT("Viper"), TEXT("Cobra")})
            if (Package.StartsWith(FString::Printf(TEXT("/Game/Models/%s/"), Name)))
                return Name;
        return {};
    }

    bool Decode(const FString& Hex, FLinearColor& Out)
    {
        if (Hex.Len()!=6) return false;
        for (TCHAR C : Hex)
            if (!FChar::IsHexDigit(C)) return false;
        Out=FLinearColor::FromSRGBColor(FColor::FromHex(Hex));
        return true;
    }

    void Apply(AShipActor& Actor, bool Enabled, const FLinearColor& Body, const FLinearColor& Trim)
    {
        auto Set=[&](UStaticMeshComponent* Surface)
        {
            if (!Surface) return;
            Surface->SetCustomPrimitiveDataVector4(HullSlot,FVector4(Body.R,Body.G,Body.B,Enabled?1.:0.));
            Surface->SetCustomPrimitiveDataVector4(MarkingSlot,FVector4(Trim.R,Trim.G,Trim.B,Enabled?1.:0.));
        };
        Set(Actor.HullMesh);
        Set(Actor.FindComponentByTag<UStaticMeshComponent>(TEXT("FleetFactionInsignia")));
    }

    struct FFinish { const TCHAR* Label; FLinearColor Body, Trim; int32 Credits; };
    struct FCollection { const TCHAR* Label; int32 First, Last, Suggested; };
    #include "FighterFinishes.inl"

    bool Supported(const FString& FamilyName)
    {
        return FamilyName == TEXT("Falcon") || FamilyName == TEXT("Viper") ||
            FamilyName == TEXT("Eagle") || FamilyName == TEXT("Zodiac") ||
            FamilyName == TEXT("Cobra") || FamilyName == TEXT("Stormhawk") ||
            FamilyName == TEXT("Thunderbolt");
    }

    const FFinish* FindFinish(const FString& Label)
    {
        for (const auto& Finish : Finishes)
            if (Label.Equals(Finish.Label, ESearchCase::IgnoreCase)) return &Finish;
        return nullptr;
    }

    void Restore(AShipActor& Actor, bool Player)
    {
        const FString Name=Family(Actor);
        if (Name.IsEmpty()) return;
        FLinearColor Body=FLinearColor::Black,Trim=FLinearColor::Black;
        FString Value,A,B;
        bool Valid=false;
        if (Player && GConfig && GConfig->GetString(Section,*Name,Value,GGameUserSettingsIni))
        {
            if (const auto* Finish=FindFinish(Value))
            {
                Body=Finish->Body;
                Trim=Finish->Trim;
                Valid=true;
            }
            else Valid=Value.Split(TEXT(" "),&A,&B) && Decode(A,Body) && Decode(B,Trim);
        }
        Apply(Actor,Valid,Body,Trim);
        if (Player)
        {
            const auto* Mark=Actor.FindComponentByTag<UStaticMeshComponent>(TEXT("FleetFactionInsignia"));
            UE_LOG(LogTemp,Display,TEXT("[FighterPaint] %s finish=%s marking=%s"), *Name,
                Valid ? *Value : TEXT("Factory"), Mark && Mark->IsVisible() ? *GetNameSafe(Mark->GetMaterial(0)) : TEXT("Hull"));
        }
    }

    void Save(const FString& Name, const FString& Value)
    {
        if (Value.IsEmpty()) GConfig->RemoveKey(Section,*Name,GGameUserSettingsIni);
        else GConfig->SetString(Section,*Name,*Value,GGameUserSettingsIni);
        GConfig->Flush(false,GGameUserSettingsIni);
        Sim* Live=Sim::GetSim();
        Ship* Pilot=Live ? Live->GetPlayerShip() : nullptr;
        auto* Actor=Pilot ? Pilot->GetNativePresentation() : nullptr;
        if (Actor && Family(*Actor)==Name) Restore(*Actor,true);
    }

    TSharedRef<SWidget> Picker(const FString& Name, TFunction<bool()> Docked, TSharedRef<FText> Feedback)
    {
        return SNew(SComboButton).IsEnabled_Lambda([Docked](){ return Docked(); })
            .ToolTipText(INVTEXT("Paint this fighter class. Suggested pack prices are for reference. No credits are charged."))
            .ButtonContent()[SNew(STextBlock).Text(FText::FromString(Name.ToUpper()))]
            .OnGetMenuContent_Lambda([Name,Docked,Feedback]() -> TSharedRef<SWidget>
            {
                FMenuBuilder Menu(true,nullptr);
                const auto Equip=[Name,Docked,Feedback](const FString& Label)
                {
                    if (!GConfig || !Docked()) return;
                    Save(Name,Label);
                    *Feedback=FText::FromString(Name+TEXT("  /  ")+(Label.IsEmpty()?FString(TEXT("Factory")):Label));
                };
                Menu.AddMenuEntry(INVTEXT("Factory finish"),FText::GetEmpty(),FSlateIcon(),
                    FUIAction(FExecuteAction::CreateLambda([Equip](){Equip(FString());})));
                for (const auto& Pack : Packs)
                {
                    const FString Title=FString::Printf(TEXT("%s    %d CR"),Pack.Label,Pack.Suggested);
                    Menu.AddSubMenu(FText::FromString(Title),INVTEXT("Suggested pack price. Preview and equip for free."),
                        FNewMenuDelegate::CreateLambda([Pack,Equip](FMenuBuilder& Items)
                    {
                        for (int32 Id=Pack.First;Id<=Pack.Last;++Id)
                        {
                            const auto& Paint=Finishes[Id-1];
                            const FString Label(Paint.Label);
                            auto Row=SNew(SHorizontalBox);
                            for (const FLinearColor& Tint : {Paint.Body,Paint.Trim})
                                Row->AddSlot().AutoWidth().Padding(1)[SNew(SColorBlock).Color(Tint).Size(FVector2D(23,15))];
                            Row->AddSlot().AutoWidth().Padding(8,0)[SNew(STextBlock).Text(FText::FromString(Label))];
                            Items.AddMenuEntry(FUIAction(FExecuteAction::CreateLambda([Label,Equip](){Equip(Label);})),Row);
                        }
                    }));
                }
                return Menu.MakeWidget();
            });
    }

    void Command(const TArray<FString>& Args)
    {
        Sim* Live=Sim::GetSim();
        Ship* Pilot=Live ? Live->GetPlayerShip() : nullptr;
        auto* Actor=Pilot ? Pilot->GetNativePresentation() : nullptr;
        if (!Actor || !GConfig) return;
        const FString Name=Family(*Actor);
        if (Name.IsEmpty()) return;
        FLinearColor A,B;
        const FString Value=FString::Join(Args,TEXT(" "));
        if (Value.Equals(TEXT("factory"),ESearchCase::IgnoreCase)) Save(Name,FString());
        else if (FindFinish(Value) || (Args.Num()==2 && Decode(Args[0],A) && Decode(Args[1],B))) Save(Name,Value);
        else UE_LOG(LogTemp,Warning,TEXT("Use SSW.FighterPaint <finish name>, RRGGBB RRGGBB or factory"));
    }

    static FAutoConsoleCommand SetFinish(TEXT("SSW.FighterPaint"),
        TEXT("Save primary hull and secondary panels for this fighter class. Use a finish name, two sRGB hex triplets or factory."),
        FConsoleCommandWithArgsDelegate::CreateStatic(&Command));
}

void AShipActor::FitFleetShuttleBayDoor(UStaticMeshComponent& Facilities, UStaticMeshComponent& Panel, double OpeningHeight)
{
    const FName Exit(TEXT("DeckExit")), Surface(TEXT("DeckSurface")), WidthMarker(TEXT("DeckWidth"));
    const double UnitsZ = GetSimulationPartTransform(Facilities).GetScale3D().Z;
    const FVector PanelSize = Panel.GetStaticMesh()->GetBounds().GetBox().GetSize();
    if (!Facilities.DoesSocketExist(Exit) || !Facilities.DoesSocketExist(Surface)
        || !Facilities.DoesSocketExist(WidthMarker) || UnitsZ <= UE_SMALL_NUMBER
        || OpeningHeight <= UE_SMALL_NUMBER || PanelSize.GetMin() <= UE_SMALL_NUMBER)
    {
        Panel.SetVisibility(false);
        return;
    }
    const FVector Sill = Facilities.GetSocketTransform(Exit, RTS_Component).GetLocation();
    const FVector Pad = Facilities.GetSocketTransform(Surface, RTS_Component).GetLocation();
    const FVector Side = Facilities.GetSocketTransform(WidthMarker, RTS_Component).GetLocation();
    const double Height = OpeningHeight / UnitsZ;
    const double Width = 2.0 * FMath::Abs(Side.Y - Pad.Y);
    const double Outward = Sill.X > Pad.X ? 1.0 : -1.0;
    // This borrowed Orion mesh has a hull-space pivot. The scaled moving panel
    // can place that pivot far outside the freight bay's distance-field bounds.
    Panel.SetAffectDistanceFieldLighting(false);
    ShuttleBayDoor = &Panel;
    ShuttleDoorCenter = Sill + FVector(-Outward * Height * 0.024, 0.0, Height * 0.5);
    ShuttleDoorScale = FVector(Height * 0.06, Width * 1.018, Height * 1.018) / PanelSize;
    ShuttleDoorRotation = FRotator(0.0, Outward > 0.0 ? 0.0 : 180.0, 0.0).Quaternion();
    UpdateFleetShuttleBayDoor(0.f);
}

void AShipActor::UpdateFleetShuttleBayDoor(float DeltaTime)
{
    auto* Panel = ShuttleBayDoor.Get();
    if (!Panel || !Panel->GetStaticMesh())
        return;
    const auto* Deck = RuntimeShip ? RuntimeShip->GetFlightDeck() : nullptr;
    ShuttleDoorHold = Deck && Deck->NeedsSharedBayDoorsOpen()
        ? 1.f : FMath::Max(0.f, ShuttleDoorHold - DeltaTime);
    ShuttleDoorOpen = FMath::FInterpConstantTo(ShuttleDoorOpen,
        ShuttleDoorHold > 0.f ? 1.f : 0.f, DeltaTime, 0.9f);
    const auto Bounds = Panel->GetStaticMesh()->GetBounds();
    const FVector Scale = ShuttleDoorScale * FVector(1.0, 1.0, FMath::Max(0.005, 1.0 - ShuttleDoorOpen));
    const FVector Center = ShuttleDoorCenter + FVector(0.0, 0.0, ShuttleDoorOpen * ShuttleDoorScale.Z * Bounds.BoxExtent.Z);
    Panel->SetRelativeTransform(FTransform(ShuttleDoorRotation,
        Center - ShuttleDoorRotation.RotateVector(Bounds.Origin * Scale), Scale));
    Panel->SetVisibility(ShuttleDoorOpen < 0.995f);
}

void AShipActor::OnConstruction(const FTransform& Transform)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_ConstructShipVisual);
    Super::OnConstruction(Transform);
    EnsureHullAttachmentHierarchy();
    RefreshFleetExterior(*this);

    // Imported hull nose is -Y; +90 yaw aligns it with the actor's +X flight axis.
    // Assign, never accumulate: existing Blueprint +90 values remain +90.
    if (VisualRoot) VisualRoot->SetRelativeRotation(FRotator(0.0f, 90.0f, 0.0f));
    // Port positions and jet rotations already use actor flight axes.
    // Reset inherited Blueprint defaults as well as native defaults.
    if (VFXRoot) VFXRoot->SetRelativeRotation(FRotator::ZeroRotator);

    UpdateDerivedPointsFromHull();
    ApplyAuthoredAttachmentDefaults();
    SyncNativeAuthoredPoints();
    SyncShipAttachmentCounts();
    SyncBlueprintActorSlots();
    RebuildTurretActors();

    if (HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
    {
        return;
    }

    if (bAutoRebuildGeneratedComponents && bRebuildOnConstruction)
    {
        RebuildMainEnginePoints();
        RebuildMainEngineEmitters();

        RebuildThrusterPoints();
        RebuildThrusterEmitters();

        RebuildWeaponMountPoints();
        RebuildTurretBasePoints();
        RebuildDockPoints();
        RebuildLandingPoints();

        if (!RuntimeShip)
        {
            RebuildNavLights();
        }
    }
}

void AShipActor::BeginPlay()
{
    EnsureHullAttachmentHierarchy();
    RefreshFleetExterior(*this);
    // Apply after Blueprint construction scripts as well as native construction.
    if (VisualRoot) VisualRoot->SetRelativeRotation(FRotator(0.0f, 90.0f, 0.0f));
    // Port positions and jet rotations already use actor flight axes.
    // Reset inherited Blueprint defaults as well as native defaults.
    if (VFXRoot) VFXRoot->SetRelativeRotation(FRotator::ZeroRotator);
    Super::BeginPlay();
    RequestNavLightUpdate();
}

void AShipActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    SetActorTickEnabled(false);
    RuntimeShip = nullptr;
    for (UAudioComponent* Audio : {EngineAudioComponent.Get(), BurnerAudioComponent.Get(), RumbleAudioComponent.Get()}) {
        if (IsValid(Audio)) { Audio->Stop(); Audio->DestroyComponent(); }
    }
    EngineAudioComponent = nullptr;
    BurnerAudioComponent = nullptr;
    RumbleAudioComponent = nullptr;
    ClearRuntimeNavLights();
    // Attached actors are independent world actors and are not owned for destruction.
    DestroyVisualActor();
    ClearRuntimeThrusters();
    ClearRuntimeMainEngines();

    Super::EndPlay(EndPlayReason);
}

namespace
{
struct FShipLightingView
{
    FConvexVolume Frustum;
    FVector Origin;
    double LodFactor;
    bool bPerspective;
};

bool ShipLightAffectsLocalView(const Ship* Vessel, const UPointLightComponent& Light)
{
    const SimRegion* Region = Vessel ? Vessel->GetRegion() : nullptr;
    UWorld* World = Light.GetWorld();
    if (!Region || !Region->IsOrbital() || !World || !World->IsGameWorld())
        return true;

    static TWeakObjectPtr<UWorld> CachedWorld;
    static uint64 CachedFrame = MAX_uint64;
    static TArray<FShipLightingView, TInlineAllocator<2>> Views;
    static const IConsoleVariable* MinimumScreenRadius = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MinScreenRadiusForLights"));
    if (CachedWorld.Get() != World || CachedFrame != GFrameCounter)
    {
        CachedWorld = World;
        CachedFrame = GFrameCounter;
        Views.Reset();
        const UGameViewportClient* Viewport = World->GetGameViewport();
        if (Viewport && Viewport->Viewport)
            for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
                if (const APlayerController* Controller = It->Get(); Controller && Controller->IsLocalController())
                    if (const ULocalPlayer* Local = Controller->GetLocalPlayer())
                    {
                        FSceneViewProjectionData Projection;
                        if (!Local->GetProjectionData(Viewport->Viewport, Projection)) continue;
                        FShipLightingView& View = Views.AddDefaulted_GetRef();
                        View.Origin = Projection.ViewOrigin;
                        View.LodFactor = Controller->LocalPlayerCachedLODDistanceFactor;
                        View.bPerspective = Projection.IsPerspectiveProjection();
                        GetViewFrustumBounds(View.Frustum, Projection.ComputeViewProjectionMatrix(), true);
                    }
    }

    // No scene view is available during initialization or in preview worlds.
    if (Views.IsEmpty()) return true;
    const FVector Position = Light.GetComponentLocation();
    const double Radius = FMath::Max(1.0, static_cast<double>(Light.AttenuationRadius));
    const double ScreenRadius = MinimumScreenRadius ? MinimumScreenRadius->GetFloat() : 0.0;
    for (const FShipLightingView& View : Views)
    {
        if (!View.Frustum.IntersectSphere(Position, Radius + 200.0)) continue;
        // Give the renderer extra distance for camera motion and FOV changes.
        const double ScreenFactor = FMath::Min(.0002, ScreenRadius / Radius) * View.LodFactor;
        if (!View.bPerspective || FVector::DistSquared(Position, View.Origin) * FMath::Square(ScreenFactor) < 1.44)
            return true;
    }
    return false;
}

void CullOrbitalShipLight(const Ship* Vessel, UPointLightComponent& Light)
{
    const bool bHidden = !Light.IsVisible() || Light.ComponentHasTag(TEXT("OrionSpineHidden")) ||
        !ShipLightAffectsLocalView(Vessel, Light);
    if (Light.bHiddenInGame != bHidden) Light.SetHiddenInGame(bHidden);
}
}

void
AShipActor::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);

    if (RuntimeShip)
    {
        // Only slow presentation for distant, unseen traffic. Never gate the
        // authoritative flight model or carrier deck transforms on a camera.
        auto* LiveSim = Sim::GetSim();
        Ship* Pilot = LiveSim ? LiveSim->GetPlayerShip() : nullptr;
        if (bFinishForPlayer != (Pilot == RuntimeShip))
        {
            bFinishForPlayer = Pilot == RuntimeShip;
            FighterPaint::Restore(*this,bFinishForPlayer);
        }
        const bool bUnseen = Pilot && Pilot != RuntimeShip && HullMesh && HullMesh->GetStaticMesh() &&
            bRuntimeVisualInitialized && !bRecoveryPresentationHeld && !RuntimeShip->IsDying() &&
            RuntimeShip->GetFlightPhase() == EOPSMode::ACTIVE && !RuntimeShip->NumFlightDecks() &&
            FVector::DistSquared(Pilot->GetLocation(), RuntimeShip->GetLocation()) > FMath::Square(5000.) &&
            GetWorld()->GetTimeSeconds() - HullMesh->GetLastRenderTimeOnScreen() > .35;
        if (bUnseen != bReducedVisualRate)
        {
            if (bUnseen) NormalVisualInterval = GetActorTickInterval();
            SetActorTickInterval(bUnseen ? FMath::Max(.1f, NormalVisualInterval) : NormalVisualInterval);
            bReducedVisualRate = bUnseen;
            if (bUnseen)
            {
                PresentMainEngineEffects(1.f, 0.f, 0.f, 0.f, false);
                PresentThrusterEffects(0.f, nullptr, {}, false);
                if (EngineAudioComponent) EngineAudioComponent->Stop();
            }
        }
        UpdateFromRuntimeShip(bUnseen ? 0.f : DeltaTime);
        // Even a reduced-rate ship must retire its light proxies when it
        // leaves the view. Continue to test the light volumes at that cadence.
        for (UNavLightComponent* Light : NavLights)
            if (Light) CullOrbitalShipLight(RuntimeShip, *Light);
        if (bUnseen)
        {
            for (UPointLightComponent* Light : RuntimeIdleEngineLights)
                if (Light) CullOrbitalShipLight(RuntimeShip, *Light);
            return;
        }
        UpdateFleetShuttleBayDoor(DeltaTime);
        UpdateTurretActors();
        UpdateMainEnginesFromRuntime(DeltaTime);
        UpdateEngineAudioFromRuntime(DeltaTime);
        UpdateThrusterVFXFromRuntime();

        if(SpaceDust)
        {
            auto* Live=Sim::GetSim();auto* Runtime=GetGameInstance()?GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>():nullptr;
            SpaceDust->SetPlayerActive(Live && Live->GetPlayerShip()==RuntimeShip &&
                (RuntimeShip->GetFlightPhase()==EOPSMode::ACTIVE || RuntimeShip->GetFlightPhase()==EOPSMode::APPROACH) &&
                (!Runtime || Runtime->GetTimeCompression()<=4));
        }
        // Normal runtime thruster updates above control the effects.
        return;
    }

    if (bUseCutsceneNavMovement)
        UpdateCutsceneNavMovement(DeltaTime);
}

void AShipActor::RefreshRuntimePresentationRegion(SimRegion* ActiveRegion, Ship* Pilot)
{
    const SimRegion* ShipRegion = RuntimeShip ? RuntimeShip->GetRegion() : nullptr;
    const bool bDormant = CVarCullInactiveRegionPresentation.GetValueOnGameThread() != 0 &&
        // Spectators and freight cameras can change region independently of the pilot.
        // Keep the carrier exception only while presenting its local pilot.
        ActiveRegion && ShipRegion && ShipRegion != ActiveRegion &&
        !(Pilot && Pilot->GetRegion() == ActiveRegion && RuntimeShip == Pilot->GetCarrier());
    SetRuntimePresentationDormant(bDormant);
}

void AShipActor::SetRuntimePresentationDormant(bool bDormant)
{
    if (bRuntimePresentationDormant == bDormant)
        return;

    bRuntimePresentationDormant = bDormant;
    if (!bDormant)
    {
        SetActorTickEnabled(bWasTickingBeforeRegionSuspended);
        if (bHiddenByRegionPresentation)
            SetActorHiddenInGame(false);
        bHiddenByRegionPresentation = false;
        if (RuntimeShip)
            UpdateFromRuntimeShip(0.0f);
        RequestNavLightUpdate();
        return;
    }

    bWasTickingBeforeRegionSuspended = IsActorTickEnabled();
    SetActorTickEnabled(false);

    // Native collision and muzzle transforms read the ship's current simulation
    // camera frame. Keep the hull components available without ticking their visuals.
    bRuntimeVisualInitialized = false;
    bHiddenByRegionPresentation = !IsHidden();
    if (bHiddenByRegionPresentation)
        SetActorHiddenInGame(true);
    if (UWorld* World = GetWorld())
        World->GetTimerManager().ClearTimer(NavLightUpdateTimer);
    bNavLightRefreshQueued = false;
    PresentMainEngineEffects(1.0f, 0.f, 0.f, 0.f, false);
    PresentThrusterEffects(0.f, nullptr, {}, false);
    for (UAudioComponent* Audio : {EngineAudioComponent.Get(), BurnerAudioComponent.Get(), RumbleAudioComponent.Get()})
        if (IsValid(Audio)) Audio->Stop();
}

void AShipActor::ConfigureForCutscene()
{
    SpawnVisualActor();

    if (VisualActor && HullMesh)
    {
        HullMesh->SetVisibility(false);
    }
    else if (HullMesh)
    {
        HullMesh->SetVisibility(true);
        HullMesh->SetCastShadow(true);
    }
}

void AShipActor::SpawnVisualActor()
{
    if (VisualActor)
    {
        return;
    }

    if (!ShipVisualBP)
    {
        return;
    }

    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }

    FActorSpawnParameters SpawnParams;
    SpawnParams.Owner = this;
    SpawnParams.Instigator = GetInstigator();

    VisualActor = World->SpawnActor<AActor>(
        ShipVisualBP,
        FVector::ZeroVector,
        FRotator::ZeroRotator,
        SpawnParams);

    if (VisualActor)
    {
        VisualActor->AttachToActor(this, FAttachmentTransformRules::KeepRelativeTransform);
        VisualActor->SetActorRelativeLocation(FVector::ZeroVector);
        VisualActor->SetActorRelativeRotation(FRotator::ZeroRotator);
        VisualActor->SetActorRelativeScale3D(FVector(1.0f, 1.0f, 1.0f));
    }
}

void AShipActor::DestroyVisualActor()
{
    if (VisualActor)
    {
        VisualActor->Destroy();
        VisualActor = nullptr;
    }
}

void AShipActor::SetHullMesh(UStaticMesh* Mesh)
{
    if (HullMesh)
    {
        HullMesh->SetStaticMesh(Mesh);
        UpdateDerivedPointsFromHull();
        if (RuntimeShip) RefreshFuelPort();
    }
}

void AShipActor::RebuildAllGeneratedComponents()
{
    RebuildMainEnginePoints();
    RebuildMainEngineEmitters();

    RebuildThrusterPoints();
    RebuildThrusterEmitters();

    RebuildWeaponMountPoints();
    RebuildTurretBasePoints();
    RebuildDockPoints();
    RebuildLandingPoints();

    if (RuntimeShip)
    {
        BuildNavLightsFromRuntime();
    }
    else
    {
        RebuildNavLights();
    }
}

void AShipActor::RebuildMainEnginePoints()
{
    ClearSceneComponentArray(MainEnginePoints);
    CreateMainEnginePoints();
}

void AShipActor::RebuildMainEngineEmitters()
{
    UE_LOG(LogTemp, Log,
        TEXT("[ShipActor] RebuildMainEngineEmitters: BEGIN Ship='%s' Points=%d"),
        *GetName(),
        MainEnginePoints.Num());

    // ----------------------------------------------------
    // Clear existing
    // ----------------------------------------------------

    ClearComponentArray(MainEngineEmitters);
    ClearPointLights(MainEngineLights);

    // ----------------------------------------------------
    // Early out
    // ----------------------------------------------------

    if (!bEnableMainEngineEmitters || !MainEngineEmitterSystem)
    {
        UE_LOG(LogTemp, Log,
            TEXT("[ShipActor] RebuildMainEngineEmitters: SKIPPED (disabled or no system)"));
        return;
    }

    // ----------------------------------------------------
    // Spawn emitters
    // ----------------------------------------------------

    for (int32 Index = 0; Index < MainEnginePoints.Num(); ++Index)
    {
        USceneComponent* Point = MainEnginePoints[Index];
        if (!Point)
        {
            continue;
        }

        const FString Name = FString::Printf(TEXT("MainEngineEmitter_%d"), Index);

        UNiagaraComponent* Emitter =
            NewObject<UNiagaraComponent>(this, MakeUniqueObjectName(this, UNiagaraComponent::StaticClass(), FName(*Name)));

        if (!Emitter)
        {
            continue;
        }

        Emitter->SetupAttachment(Point);
        Emitter->SetAutoActivate(false);
        Emitter->RegisterComponent();

        Emitter->SetAsset(MainEngineEmitterSystem);
        Emitter->SetRelativeLocation(FVector::ZeroVector);
        Emitter->SetRelativeScale3D(MainEngineEmitterRelativeScale);
        Emitter->SetRelativeRotation(MainEngineEmitterRelativeRotation);

        // ----------------------------------------------------
        // Engine ON/OFF control
        // ----------------------------------------------------



        if (bMainEnginesActive)
        {
            Emitter->Activate(true);
        }
        else
        {
            Emitter->Deactivate();
        }

        MainEngineEmitters.Add(Emitter);

        // ----------------------------------------------------
        // Engine glow light
        // ----------------------------------------------------

        const FString LightName = FString::Printf(TEXT("MainEngineLight_%d"), Index);

        UPointLightComponent* Light =
            NewObject<UPointLightComponent>(this, MakeUniqueObjectName(this, UPointLightComponent::StaticClass(), FName(*LightName)));

        if (Light)
        {
            Light->SetupAttachment(Point);
            Light->RegisterComponent();

            Light->SetRelativeLocation(FVector::ZeroVector);

            Light->SetLightColor(FLinearColor(0.6f, 0.7f, 1.0f)); // bluish engine glow

            Light->SetIntensity(1500.0f);
            Light->SetAttenuationRadius(300.0f);

            Light->SetCastShadows(false);
            Light->SetUseInverseSquaredFalloff(true);
            Light->SetMobility(EComponentMobility::Movable);

            Light->SetVisibility(bMainEnginesActive);
            Light->SetHiddenInGame(!bMainEnginesActive);

            MainEngineLights.Add(Light);
        }
    }

    UE_LOG(LogTemp, Log,
        TEXT("[ShipActor] RebuildMainEngineEmitters: END Created=%d"),
        MainEngineEmitters.Num());
}

void AShipActor::RebuildThrusterPoints()
{
    ClearComponentArray(ThrusterPoints);

    for (int32 Index = 0; Index < ThrusterPointDefs.Num(); ++Index)
    {
        const FShipPointDef& PointDef = ThrusterPointDefs[Index];

        const FString Name = FString::Printf(TEXT("ThrusterPoint_%d"), Index);

        USceneComponent* PointComp = NewObject<USceneComponent>(this, MakeUniqueObjectName(this, USceneComponent::StaticClass(), FName(*Name)));
        if (!PointComp)
        {
            continue;
        }

        PointComp->SetupAttachment(RootComponent);
        PointComp->RegisterComponent();
        PointComp->SetRelativeLocation(PointDef.LocalOffset);
        PointComp->SetRelativeRotation(PointDef.LocalRotation);

        ThrusterPoints.Add(PointComp);
    }
}

void AShipActor::RebuildWeaponMountPoints()
{
    // Native authoring components belong to the C++ actor and must survive
    // Blueprint reconstruction. Never DestroyComponent() on those subobjects.
    for (USceneComponent* Point : WeaponMountPoints)
    {
        if (IsValid(Point) && !AuthoredWeaponPointComponents.ContainsByPredicate([Point](const TObjectPtr<USceneComponent>& Entry) { return Entry.Get() == Point; }))
            Point->DestroyComponent();
    }
    WeaponMountPoints.Empty();
    CreateWeaponMountPoints();
}

void AShipActor::RebuildTurretBasePoints()
{
    for (USceneComponent* Point : TurretBasePoints)
    {
        if (IsValid(Point) && !AuthoredTurretPointComponents.ContainsByPredicate([Point](const TObjectPtr<USceneComponent>& Entry) { return Entry.Get() == Point; }))
            Point->DestroyComponent();
    }
    TurretBasePoints.Empty();
    CreateTurretBasePoints();
}

void AShipActor::RebuildDockPoints()
{
    ClearSceneComponentArray(DockPoints);
    CreateDockPoints();
}

void AShipActor::RebuildLandingPoints()
{
    ClearSceneComponentArray(LandingPoints);
    CreateLandingPoints();
}

void AShipActor::RefreshNavLights()
{
    RebuildNavLights();
}

void AShipActor::RebuildNavLights()
{
    UE_LOG(LogTemp, Log,
        TEXT("[ShipActor] RebuildNavLights: BEGIN Ship='%s' DefCount=%d"),
        *GetName(),
        NavLightDefs.Num());

    // ----------------------------------------------------
    // Clear existing
    // ----------------------------------------------------

    ClearNavLightArray(NavLights);
    ClearNavLightVisuals();

    // ----------------------------------------------------
    // Early out
    // ----------------------------------------------------

    if (!bEnableNavLights || !LightRoot || NavLightDefs.Num() == 0)
    {
        UE_LOG(LogTemp, Log,
            TEXT("[ShipActor] RebuildNavLights: SKIPPED"));
        return;
    }

    // ----------------------------------------------------
    // Build lights
    // ----------------------------------------------------

    for (int32 Index = 0; Index < NavLightDefs.Num(); ++Index)
    {
        FShipNavLightDef Def = NavLightDefs[Index];
        Def.LocalOffset = FitNavLightToHull(Def.LocalOffset, *LightRoot, NavLightBulbMesh);

        const FString Name = FString::Printf(TEXT("NavLight_%d"), Index);

        // ----------------------------------------------------
        // LOGIC COMPONENT
        // ----------------------------------------------------

        UNavLightComponent* NavLight =
            NewObject<UNavLightComponent>(this, MakeUniqueObjectName(this, UNavLightComponent::StaticClass(), FName(*Name)));

        if (!NavLight)
        {
            continue;
        }

        NavLight->SetupAttachment(LightRoot);
        NavLight->RegisterComponent();

        NavLight->ApplyDefinition(Def);
        NavLight->SetGlobalMultipliers(
            NavLightIntensityMultiplier,
            NavLightRadiusMultiplier);

        NavLights.Add(NavLight);

        // ----------------------------------------------------
        // BULB MESH + MATERIAL (FIXED SCALE)
        // ----------------------------------------------------

        if (NavLightBulbMesh)
        {
            const FString BulbName = FString::Printf(TEXT("NavLightBulb_%d"), Index);

            UStaticMeshComponent* Bulb =
                NewObject<UStaticMeshComponent>(this, MakeUniqueObjectName(this, UStaticMeshComponent::StaticClass(), FName(*BulbName)));

            if (Bulb)
            {
                Bulb->SetupAttachment(LightRoot);
                Bulb->RegisterComponent();

                Bulb->SetStaticMesh(NavLightBulbMesh);
                Bulb->SetRelativeLocation(Def.LocalOffset);
                Bulb->SetRelativeRotation(Def.LocalRotation);

                Bulb->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Bulb->SetGenerateOverlapEvents(false);
                Bulb->SetMobility(EComponentMobility::Movable);

                Bulb->SetRelativeScale3D(FVector(0.02f));

                // ---- MATERIAL ----

                if (NavLightBulbMaterial)
                {
                    UMaterialInstanceDynamic* MID =
                        UMaterialInstanceDynamic::Create(NavLightBulbMaterial, this);

                    if (MID)
                    {
                        MID->SetVectorParameterValue(TEXT("GlowColor"), Def.Color);

                        MID->SetScalarParameterValue(
                            TEXT("GlowIntensity"),
                            RunningLightBulbGlow(Def.Intensity, NavLightIntensityMultiplier));

                        Bulb->SetMaterial(0, MID);
                        NavLightBulbMIDs.Add(MID);
                    }
                    else
                    {
                        NavLightBulbMIDs.Add(nullptr);
                    }
                }
                else
                {
                    NavLightBulbMIDs.Add(nullptr);
                }

                NavLightBulbMeshes.Add(Bulb);
            }
        }
    }

    RequestNavLightUpdate();

    UE_LOG(LogTemp, Log,
        TEXT("[ShipActor] RebuildNavLights: END Created=%d"),
        NavLights.Num());
}
void AShipActor::ApplyLegacyTransform(const FVector& Loc, const FVector& Rot)
{
    SetActorLocation(ConvertLegacyLocation(Loc));
    SetActorRotation(ConvertLegacyRotation(Rot));
}

FVector AShipActor::ConvertLegacyLocation(const FVector& V)
{
    return FVector(V.X, V.Y, V.Z);
}

FRotator AShipActor::ConvertLegacyRotation(const FVector& V)
{
    return FRotator(V.Y, V.X, V.Z);
}

void AShipActor::UpdateDerivedPointsFromHull()
{
    if (HullMesh && HullMesh->GetStaticMesh())
    {
        const FVector Extent = HullMesh->Bounds.BoxExtent;
        FocusPoint->SetRelativeLocation(FVector(0.0f, 0.0f, Extent.Z * 0.5f));
    }
    else
    {
        FocusPoint->SetRelativeLocation(FocusPointOffset);
    }

    BridgePoint->SetRelativeLocation(BridgePointOffset);
    ChasePoint->SetRelativeLocation(ChasePointOffset);

    DriveCenterPoint->SetRelativeLocation(DriveCenterPointOffset);
    QuantumPoint->SetRelativeLocation(QuantumPointOffset);
    ShieldPoint->SetRelativeLocation(ShieldPointOffset);
    SensorPoint->SetRelativeLocation(SensorPointOffset);
    NavPoint->SetRelativeLocation(NavPointOffset);
    ComputerPointA->SetRelativeLocation(ComputerPointAOffset);
    ComputerPointB->SetRelativeLocation(ComputerPointBOffset);
    ReactorPoint->SetRelativeLocation(ReactorPointOffset);
}

void AShipActor::SetNavLightsEnabled(bool bEnabled)
{
    if (bEnableNavLights == bEnabled)
        return;

    bEnableNavLights = bEnabled;
    if (bEnabled && NavLights.IsEmpty() && HasActorBegunPlay())
    {
        if (RuntimeShip || SnapshotVisualDesign)
            BuildNavLightsFromRuntime();
        else
            RebuildNavLights();
        return;
    }
    RequestNavLightUpdate();
}

void AShipActor::SetNavLightIntensityMultiplier(float Multiplier)
{
    if (NavLightIntensityMultiplier == Multiplier)
        return;

    NavLightIntensityMultiplier = Multiplier;
    RequestNavLightUpdate();
}

void AShipActor::RequestNavLightUpdate()
{
    UWorld* World = GetWorld();
    if (!World || !World->IsGameWorld() || NavLights.IsEmpty() || bNavLightRefreshQueued || bRuntimePresentationDormant)
        return;

    FTimerManager& Timers = World->GetTimerManager();
    Timers.ClearTimer(NavLightUpdateTimer);
    bNavLightRefreshQueued = true;
    NavLightUpdateTimer = Timers.SetTimerForNextTick(this, &AShipActor::UpdateNavLights);
}

void AShipActor::UpdateNavLights()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_PresentNavLights);
    bNavLightRefreshQueued = false;
    UWorld* World = GetWorld();
    if (!World || NavLights.IsEmpty())
        return;

    const bool bIntensityChanged = PresentedNavLightIntensity != NavLightIntensityMultiplier;
    PresentedNavLightIntensity = NavLightIntensityMultiplier;

    constexpr double SequenceInterval = 0.20;
    const double WorldTime = World->GetTimeSeconds();
    const double SequenceElapsed = FMath::Max(0.0, WorldTime - NavLightSequenceStarted);
    const int32 SequenceIndex = static_cast<int32>(FMath::Fmod(SequenceElapsed / SequenceInterval, static_cast<double>(NavLights.Num())));
    double NextChange = TNumericLimits<double>::Max();

    for (int32 Index = 0; Index < NavLights.Num(); ++Index)
    {
        UNavLightComponent* Light = NavLights[Index];
        if (!Light)
            continue;

        const FShipNavLightDef& Def = Light->GetDefinition();
        bool bVisible = bEnableNavLights;
        if (bVisible && RuntimeShip && RuntimeNavLightSystemIndices.IsValidIndex(Index))
        {
            const int32 SystemIndex = RuntimeNavLightSystemIndices[Index];
            const NavLight* System = SystemIndex < RuntimeShip->navlights.size() ? RuntimeShip->navlights[SystemIndex] : nullptr;
            bVisible = System && System->IsEnabled();
        }
        else if (bVisible && SnapshotVisualDesign && RuntimeNavLightSystemIndices.IsValidIndex(Index))
        {
            const int32 SystemIndex = RuntimeNavLightSystemIndices[Index];
            bVisible = SystemIndex < 32 && (SnapshotNavLights & (1u << SystemIndex)) != 0;
        }

        if (bVisible && Def.Mode == EShipNavLightMode::Blink)
        {
            const double Period = FMath::Max(0.05, static_cast<double>(Def.BlinkInterval));
            double Phase = FMath::Fmod(WorldTime + Def.PhaseOffset * Period, Period);
            if (Phase < 0.0) Phase += Period;
            bVisible = Phase < Period * 0.5;
            NextChange = FMath::Min(NextChange, (bVisible ? Period * 0.5 : Period) - Phase);
        }
        else if (bVisible && Def.Mode == EShipNavLightMode::Sequence)
        {
            bVisible = Index == SequenceIndex;
            NextChange = FMath::Min(NextChange, SequenceInterval - FMath::Fmod(SequenceElapsed, SequenceInterval));
        }

        if (bVisible == Light->IsVisible() && !bIntensityChanged)
            continue;

        Light->SetVisibility(bVisible);
        CullOrbitalShipLight(RuntimeShip, *Light);
        if (NavLightBulbMeshes.IsValidIndex(Index) && NavLightBulbMeshes[Index])
        {
            NavLightBulbMeshes[Index]->SetVisibility(bVisible);
            NavLightBulbMeshes[Index]->SetHiddenInGame(!bVisible);
        }
        if (NavLightBulbMIDs.IsValidIndex(Index) && NavLightBulbMIDs[Index])
        {
            NavLightBulbMIDs[Index]->SetScalarParameterValue(TEXT("GlowIntensity"),
                bVisible ? RunningLightBulbGlow(Def.Intensity, NavLightIntensityMultiplier) : 0.0f);
        }
    }

    if (NextChange < TNumericLimits<double>::Max())
    {
        World->GetTimerManager().SetTimer(NavLightUpdateTimer, this, &AShipActor::UpdateNavLights,
            static_cast<float>(FMath::Max(0.005, NextChange)), false);
    }
}

void AShipActor::CreateMainEnginePoints()
{
    if (MainEnginePointDefs.Num() > 0)
    {
        for (int32 Index = 0; Index < MainEnginePointDefs.Num(); ++Index)
        {
            const FShipPointDef& Def = MainEnginePointDefs[Index];
            USceneComponent* Point = CreateGeneratedPoint(
                TEXT("MainEnginePoint"),
                Index,
                Def.LocalOffset,
                Def.LocalRotation);

            if (Point)
            {
                MainEnginePoints.Add(Point);
            }
        }

        return;
    }

    const int32 Count = FMath::Max(0, NumMainEnginePoints);

    for (int32 Index = 0; Index < Count; ++Index)
    {
        float YOffset = 0.0f;

        if (Count > 1)
        {
            const float Alpha = (float)Index / (float)(Count - 1);
            YOffset = -MainEngineSpread + (2.0f * MainEngineSpread * Alpha);
        }

        USceneComponent* Point = CreateGeneratedPoint(
            TEXT("MainEnginePoint"),
            Index,
            FVector(MainEngineX, YOffset, 0.0f),
            FRotator::ZeroRotator);

        if (Point)
        {
            MainEnginePoints.Add(Point);
        }
    }
}

void AShipActor::CreateThrusterPoints()
{
    if (ThrusterPointDefs.Num() > 0)
    {
        for (int32 Index = 0; Index < ThrusterPointDefs.Num(); ++Index)
        {
            const FShipPointDef& Def = ThrusterPointDefs[Index];
            USceneComponent* Point = CreateGeneratedPoint(
                TEXT("ThrusterPoint"),
                Index,
                Def.LocalOffset,
                Def.LocalRotation);

            if (Point)
            {
                ThrusterPoints.Add(Point);
            }
        }

        return;
    }

    const int32 Count = FMath::Max(0, NumThrusterPoints);

    for (int32 Index = 0; Index < Count; ++Index)
    {
        float YOffset = 0.0f;

        if (Count > 1)
        {
            const float Alpha = (float)Index / (float)(Count - 1);
            YOffset = -ThrusterSpread + (2.0f * ThrusterSpread * Alpha);
        }

        USceneComponent* Point = CreateGeneratedPoint(
            TEXT("ThrusterPoint"),
            Index,
            FVector(ThrusterX, YOffset, 0.0f),
            FRotator::ZeroRotator);

        if (Point)
        {
            ThrusterPoints.Add(Point);
        }
    }
}

void AShipActor::SyncShipAttachmentCounts()
{
    // The .def-authored arrays, not a fixed capacity, own the presentation counts.
    NumWeaponMountPoints = WeaponMountPointDefs.Num();
    NumTurretBasePoints = TurretBasePointDefs.Num();
}

void AShipActor::CreateWeaponMountPoints()
{
    SyncShipAttachmentCounts();
    SyncNativeAuthoredPoints();
    WeaponMountPoints.Reset();
    for (const TObjectPtr<USceneComponent>& Point : AuthoredWeaponPointComponents)
        if (Point) WeaponMountPoints.Add(Point.Get());
}

void AShipActor::CreateTurretBasePoints()
{
    SyncShipAttachmentCounts();
    SyncNativeAuthoredPoints();
    TurretBasePoints.Reset();
    for (const TObjectPtr<USceneComponent>& Point : AuthoredTurretPointComponents)
        if (Point) TurretBasePoints.Add(Point.Get());
}

void AShipActor::CreateDockPoints()
{
    if (DockPointDefs.Num() > 0)
    {
        for (int32 Index = 0; Index < DockPointDefs.Num(); ++Index)
        {
            const FShipPointDef& Def = DockPointDefs[Index];
            USceneComponent* Point = CreateGeneratedPoint(
                TEXT("DockPoint"),
                Index,
                Def.LocalOffset,
                Def.LocalRotation);

            if (Point)
            {
                DockPoints.Add(Point);
            }
        }

        return;
    }

    const int32 Count = FMath::Max(0, NumDockPoints);

    for (int32 Index = 0; Index < Count; ++Index)
    {
        const float X = 0.0f;
        const float Y = ((Index % 2) == 0) ? -120.0f : 120.0f;
        const float Z = 0.0f;

        USceneComponent* Point = CreateGeneratedPoint(
            TEXT("DockPoint"),
            Index,
            FVector(X, Y, Z),
            FRotator::ZeroRotator);

        if (Point)
        {
            DockPoints.Add(Point);
        }
    }
}

void AShipActor::CreateLandingPoints()
{
    if (LandingPointDefs.Num() > 0)
    {
        for (int32 Index = 0; Index < LandingPointDefs.Num(); ++Index)
        {
            const FShipPointDef& Def = LandingPointDefs[Index];
            USceneComponent* Point = CreateGeneratedPoint(
                TEXT("LandingPoint"),
                Index,
                Def.LocalOffset,
                Def.LocalRotation);

            if (Point)
            {
                LandingPoints.Add(Point);
            }
        }

        return;
    }

    const int32 Count = FMath::Max(0, NumLandingPoints);

    for (int32 Index = 0; Index < Count; ++Index)
    {
        const float X = 0.0f;
        const float Y = (float)(Index * 80.0f);
        const float Z = -40.0f;

        USceneComponent* Point = CreateGeneratedPoint(
            TEXT("LandingPoint"),
            Index,
            FVector(X, Y, Z),
            FRotator::ZeroRotator);

        if (Point)
        {
            LandingPoints.Add(Point);
        }
    }
}

USceneComponent* AShipActor::CreateGeneratedPoint(
    const FString& BaseName,
    int32 Index,
    const FVector& LocalOffset,
    const FRotator& LocalRotation)
{
    // Falcon's constructor configures weapon hardpoints while Unreal is loading
    // the class. Do not create/register dynamic components on the CDO or before
    // the actor belongs to a world. OnConstruction rebuilds them for live actors.
    if (HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || !GetWorld())
    {
        UE_LOG(LogTemp, Log,
            TEXT("[ShipActor] Deferring generated point '%s_%d' until actor construction: %s"),
            *BaseName, Index, *GetName());
        return nullptr;
    }

    if (!IsValid(PointRoot))
    {
        UE_LOG(LogTemp, Error, TEXT("[ShipActor] CreateGeneratedPoint: missing PointRoot on %s"), *GetName());
        return nullptr;
    }

    // DestroyComponent() does not immediately remove the UObject from its outer.
    // Construction-script reruns must not reuse an object name still occupied.
    const FString Name = FString::Printf(TEXT("%s_%d"), *BaseName, Index);
    const FName UniqueName = MakeUniqueObjectName(this, USceneComponent::StaticClass(), FName(*Name));
    USceneComponent* Point = NewObject<USceneComponent>(this, UniqueName);

    if (!Point)
    {
        return nullptr;
    }

    Point->SetupAttachment(PointRoot);
    Point->SetRelativeLocation(LocalOffset);
    Point->SetRelativeRotation(LocalRotation);
    Point->RegisterComponent();

    return Point;
}

void AShipActor::ClearSceneComponentArray(TArray<USceneComponent*>& Components)
{
    for (USceneComponent* Component : Components)
    {
        if (Component)
        {
            Component->DestroyComponent();
        }
    }

    Components.Empty();
}

void AShipActor::ClearNavLightArray(TArray<UNavLightComponent*>& Components)
{
    for (UNavLightComponent* Component : Components)
    {
        if (Component)
        {
            Component->DestroyComponent();
        }
    }

    Components.Empty();
}

void AShipActor::ClearNavLightVisuals()
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(NavLightUpdateTimer);
        NavLightSequenceStarted = World->GetTimeSeconds();
    }
    bNavLightRefreshQueued = false;
    RuntimeNavLightSystemIndices.Reset();
    for (int32 i = 0; i < NavLightBulbMeshes.Num(); ++i)
    {
        UStaticMeshComponent* Comp = NavLightBulbMeshes[i];
        if (Comp)
        {
            Comp->DestroyComponent();
        }
    }
    NavLightBulbMeshes.Empty();

    NavLightBulbMIDs.Empty();
}

void AShipActor::RebuildThrusterEmitters()
{
    UE_LOG(LogTemp, Log,
        TEXT("[ShipActor] RebuildThrusterEmitters: BEGIN Ship='%s' Points=%d"),
        *GetName(),
        ThrusterPoints.Num());

    // ----------------------------------------------------
    // Clear existing
    // ----------------------------------------------------

    ClearComponentArray(ThrusterEmitters);

    // ----------------------------------------------------
    // Early out
    // ----------------------------------------------------

    if (!bEnableThrusterEmitters || !ThrusterEmitterSystem)
    {
        UE_LOG(LogTemp, Log,
            TEXT("[ShipActor] RebuildThrusterEmitters: SKIPPED (disabled or no system)"));
        return;
    }

    // ----------------------------------------------------
    // Spawn emitters
    // ----------------------------------------------------

    for (int32 Index = 0; Index < ThrusterPoints.Num(); ++Index)
    {
        USceneComponent* Point = ThrusterPoints[Index];
        if (!Point)
        {
            continue;
        }

        const FString Name = FString::Printf(TEXT("ThrusterEmitter_%d"), Index);

        UNiagaraComponent* Emitter =
            NewObject<UNiagaraComponent>(this, MakeUniqueObjectName(this, UNiagaraComponent::StaticClass(), FName(*Name)));

        if (!Emitter)
        {
            continue;
        }

        Emitter->SetupAttachment(Point);
        Emitter->SetAutoActivate(false);
        Emitter->RegisterComponent();

        Emitter->SetAsset(ThrusterEmitterSystem);
        Emitter->SetRelativeLocation(FVector::ZeroVector);
        Emitter->SetRelativeRotation(ThrusterEmitterRelativeRotation);
        Emitter->SetRelativeScale3D(ThrusterEmitterRelativeScale);

        // ----------------------------------------------------
        // Thruster ON/OFF control
        // ----------------------------------------------------



        if (bThrustersActive)
        {
            Emitter->Activate(true);
        }
        else
        {
            Emitter->Deactivate();
        }

        ThrusterEmitters.Add(Emitter);
    }

    UE_LOG(LogTemp, Log,
        TEXT("[ShipActor] RebuildThrusterEmitters: END Created=%d"),
        ThrusterEmitters.Num());
}

USceneComponent* AShipActor::GetMainEnginePoint(int32 Index) const
{
    return MainEnginePoints.IsValidIndex(Index) ? MainEnginePoints[Index] : nullptr;
}

USceneComponent* AShipActor::GetThrusterPoint(int32 Index) const
{
    return ThrusterPoints.IsValidIndex(Index) ? ThrusterPoints[Index] : nullptr;
}

USceneComponent* AShipActor::GetWeaponMountPoint(int32 Index) const
{
    return WeaponMountPoints.IsValidIndex(Index) ? WeaponMountPoints[Index] : nullptr;
}

USceneComponent* AShipActor::GetTurretBasePoint(int32 Index) const
{
    return TurretBasePoints.IsValidIndex(Index) ? TurretBasePoints[Index] : nullptr;
}

USceneComponent* AShipActor::GetDockPoint(int32 Index) const
{
    return DockPoints.IsValidIndex(Index) ? DockPoints[Index] : nullptr;
}

USceneComponent* AShipActor::GetLandingPoint(int32 Index) const
{
    return LandingPoints.IsValidIndex(Index) ? LandingPoints[Index] : nullptr;
}

USceneComponent* AShipActor::FindWeaponMountPointByName(FName PointName) const
{
    if (PointName.IsNone())
    {
        return nullptr;
    }

    for (int32 Index = 0; Index < WeaponMountPointDefs.Num(); ++Index)
    {
        if (WeaponMountPointDefs[Index].PointName == PointName)
        {
            return WeaponMountPoints.IsValidIndex(Index) ? WeaponMountPoints[Index] : nullptr;
        }
    }

    return nullptr;
}

USceneComponent* AShipActor::FindTurretBasePointByName(FName PointName) const
{
    if (PointName.IsNone())
    {
        return nullptr;
    }

    for (int32 Index = 0; Index < TurretBasePointDefs.Num(); ++Index)
    {
        if (TurretBasePointDefs[Index].PointName == PointName)
        {
            return TurretBasePoints.IsValidIndex(Index) ? TurretBasePoints[Index] : nullptr;
        }
    }

    return nullptr;
}

bool AShipActor::AreMainEnginesActive() const
{
    return bMainEnginesActive;
}

bool AShipActor::AreThrustersActive() const
{
    return bThrustersActive;
}

void AShipActor::SetMainEnginesActive(bool bActive)
{
    bMainEnginesActive = bActive;

    for (TObjectPtr<UNiagaraComponent>& Emitter : MainEngineEmitters)
    {
        if (Emitter)
        {
            if (bMainEnginesActive)
            {
                Emitter->Activate(true);
            }
            else
            {
                Emitter->Deactivate();
            }
        }
    }

    for (TObjectPtr<UPointLightComponent>& Light : MainEngineLights)
    {
        if (Light)
        {
            Light->SetVisibility(bMainEnginesActive);
            Light->SetHiddenInGame(!bMainEnginesActive);
        }
    }
}

void AShipActor::SetThrustersActive(bool bActive)
{
    bThrustersActive = bActive;

    for (TObjectPtr<UNiagaraComponent>& Emitter : ThrusterEmitters)
    {
        if (Emitter)
        {
            if (bThrustersActive)
            {
                Emitter->Activate(true);
            }
            else
            {
                Emitter->Deactivate();
            }
        }
    }
}

FVector AShipActor::ConvertLegacyRegionLocToUELocal(const FVector& LegacyLoc) const
{
    /*
     * Starshatter legacy local axes:
     * X = side
     * Y = forward/depth
     * Z = up
     *
     * Unreal local axes:
     * X = forward/depth
     * Y = side
     * Z = up
     */
    return FVector(
        LegacyLoc.Y,
        LegacyLoc.X,
        LegacyLoc.Z);
}

void AShipActor::SetCutsceneNavMovement(
    const FVector& InStartLegacy,
    const FVector& InTargetLegacy,
    float InSpeed)
{
    CutsceneStartLocal = ConvertLegacyRegionLocToUELocal(InStartLegacy);
    CutsceneTargetLocal = ConvertLegacyRegionLocToUELocal(InTargetLegacy);
    CutsceneMoveSpeed = FMath::Max(InSpeed, 1.0f);
    bUseCutsceneNavMovement = true;

    SetActorRelativeLocation(CutsceneStartLocal);

    const FVector Direction = CutsceneTargetLocal - CutsceneStartLocal;
    if (!Direction.IsNearlyZero())
    {
        const FRotator MoveRotation = Direction.Rotation();
        SetActorRelativeRotation(MoveRotation);
    }

    UE_LOG(LogTemp, Log,
        TEXT("[ShipActor] SetCutsceneNavMovement Actor=%s StartLegacy=%s TargetLegacy=%s StartUE=%s TargetUE=%s Speed=%.2f"),
        *GetName(),
        *InStartLegacy.ToString(),
        *InTargetLegacy.ToString(),
        *CutsceneStartLocal.ToString(),
        *CutsceneTargetLocal.ToString(),
        CutsceneMoveSpeed);
}


void AShipActor::SetCutsceneLocalMovement(
    const FVector& InStartLocal,
    const FVector& InTargetLocal,
    float InSpeed)
{
    CutsceneStartLocal = InStartLocal;
    CutsceneTargetLocal = InTargetLocal;
    CutsceneMoveSpeed = FMath::Max(InSpeed, 1.0f);
    bUseCutsceneNavMovement = true;

    if (GetRootComponent())
    {
        GetRootComponent()->SetRelativeLocation(CutsceneStartLocal);
    }

    const FVector Direction = CutsceneTargetLocal - CutsceneStartLocal;
    if (!Direction.IsNearlyZero())
    {
        GetRootComponent()->SetRelativeRotation(Direction.Rotation());
    }

    UE_LOG(LogTemp, Log,
        TEXT("[ShipActor] SetCutsceneLocalMovement Actor=%s Start=%s Target=%s Speed=%.2f"),
        *GetName(),
        *CutsceneStartLocal.ToString(),
        *CutsceneTargetLocal.ToString(),
        CutsceneMoveSpeed);
}

void AShipActor::UpdateCutsceneNavMovement(float DeltaTime)
{
    if (!GetRootComponent())
    {
        return;
    }

    const FVector CurrentLocal = GetRootComponent()->GetRelativeLocation();

    const FVector ToTarget = CutsceneTargetLocal - CurrentLocal;
    const float DistanceRemaining = ToTarget.Size();

    if (DistanceRemaining <= KINDA_SMALL_NUMBER)
    {
        GetRootComponent()->SetRelativeLocation(CutsceneTargetLocal);
        bUseCutsceneNavMovement = false;

        UE_LOG(LogTemp, Log,
            TEXT("[ShipActor] Cutscene movement complete Actor=%s Final=%s"),
            *GetName(),
            *CutsceneTargetLocal.ToString());

        return;
    }

    const FVector Direction = ToTarget / DistanceRemaining;
    const float Step = CutsceneMoveSpeed * DeltaTime;

    FVector NewLocal;

    if (Step >= DistanceRemaining)
    {
        NewLocal = CutsceneTargetLocal;
        bUseCutsceneNavMovement = false;
    }
    else
    {
        NewLocal = CurrentLocal + (Direction * Step);
    }

    GetRootComponent()->SetRelativeLocation(NewLocal);
    GetRootComponent()->SetRelativeRotation(Direction.Rotation());
}

void AShipActor::PrepareLaunchVisual(const ShipDesign& Design)
{
    PreparedLaunchDesign = &Design;
    InitializeSnapshotPropulsion(&Design);
    RefreshFuelPort();
    CreateEngineAudioComponents();
}

void AShipActor::BindRuntimeShip(Ship* InShip)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_BindShipVisual);
    const bool bMatchingLaunchVisual = InShip && PreparedLaunchDesign == InShip->Design();
    const UStaticMesh* PreparedHull = bMatchingLaunchVisual && HullMesh ? HullMesh->GetStaticMesh().Get() : nullptr;
    if (PreparedLaunchDesign)
        SnapshotVisualDesign = nullptr;
    PreparedLaunchDesign = nullptr;
    EnsureHullAttachmentHierarchy();
    if (RuntimeShip != InShip)
    {
        if (InShip)
            SetRuntimePresentationDormant(false);
        bRuntimeVisualInitialized = false;
        ReleaseRecoveryPresentation();
    }
    for (auto& Entry : RuntimeTurretBaseRestRotations)
        if (IsValid(Entry.Key)) Entry.Key->SetRelativeRotation(Entry.Value);
    RuntimeTurretBaseRestRotations.Reset();
    for (auto& Component : NativeWeaponHardpoints)
        if (auto* Mount = Cast<UShipWeaponMountComponent>(Component.Get())) Mount->ClearRuntimeWeapon();
    RestoreHullSkin();
    if(RuntimeShip && RuntimeShip!=InShip) RuntimeShip->BindNativePresentation(nullptr);
    RuntimeShip = InShip;
    if (InShip)
        RefreshFleetExterior(*this);
    PresentedHullDamage=-1.f;
    if(HullMesh)
    {
        HullMesh->SetCustomPrimitiveDataFloat(0,0.f);
        HullMesh->SetCustomPrimitiveDataFloat(1,InShip?float(GetTypeHash(FString(InShip->GetName()))%65536)/65536.f:0.f);
        ApplyFleetRoleMarkings(*HullMesh, InShip ? InShip->Design() : nullptr, InShip ? InShip->Registry() : nullptr);
    }
    if (GIsEditor) NativeGeometry.Reset();
    if (bFinishForPlayer)
    {
        FighterPaint::Restore(*this,false);
        bFinishForPlayer=false;
    }
    if(InShip) InShip->BindNativePresentation(this);
    const bool bUsePreparedVisual = PreparedHull && HullMesh && HullMesh->GetStaticMesh().Get() == PreparedHull;
    if (!bUsePreparedVisual) RefreshFuelPort();
    if (auto* Emblem = FindComponentByTag<UStaticMeshComponent>(TEXT("FleetFactionInsignia")))
        ApplyFleetFactionInsignia(*this, *Emblem);

    // Once per bind, not per frame. Flight-axis dimensions are independent of
    // world heading and include the actual BP actor/component scale hierarchy.
    if (InShip && HullMesh && HullMesh->GetStaticMesh())
    {
        const FTransform HullInFlightFrame = GetSimulationPartTransform(*HullMesh);
        const FBoxSphereBounds NavigationBounds = HullMesh->CalcBounds(HullInFlightFrame);
        const FVector Size = NavigationBounds.GetBox().GetSize();
        // Retain authored asset and component scale. The presentation-only
        // conversion has already been removed from this flight frame.
        const double NavigationRadius = NavigationBounds.Origin.Size() + NavigationBounds.SphereRadius;
        InShip->SetNavigationHullRadius(NavigationRadius);
        InShip->ExpandNativeCollisionRadius(NavigationRadius);
        UE_LOG(LogTemp, Display, TEXT("[AutoNavHull] Ship='%hs' DesignRadius=%.3f HullRadius=%.3f ArrivalRadius=%.3f"),
            InShip->GetName(), InShip->GetRadius(), InShip->GetNavigationHullRadius(),
            LegacyWaypointArrival::Radius(InShip->GetNavigationHullRadius()));
        UE_LOG(LogTemp, Display,
            TEXT("[ShipVisualSizing] BP=%s Ship='%hs' Mesh=%s ActorScale=%s VisualScale=%s HullScale=%s VisualRotation=%s LengthX=%.2f BeamY=%.2f HeightZ=%.2f sim metres"),
            *GetClass()->GetPathName(), InShip->GetName(), *HullMesh->GetStaticMesh()->GetPathName(),
            *GetActorScale3D().ToString(),
            VisualRoot ? *VisualRoot->GetRelativeScale3D().ToString() : TEXT("none"),
            *HullMesh->GetRelativeScale3D().ToString(),
            VisualRoot ? *VisualRoot->GetRelativeRotation().ToString() : TEXT("none"),
            Size.X, Size.Y, Size.Z);
        for (int32 SlotIndex = 0; SlotIndex < HullMesh->GetNumMaterials(); ++SlotIndex)
        {
            UMaterialInterface* Material = HullMesh->GetMaterial(SlotIndex);
            UE_LOG(LogTemp, Display, TEXT("[ShipVisualSizing] BP=%s MaterialSlot=%d Material=%s"),
                *GetClass()->GetName(), SlotIndex, Material ? *Material->GetPathName() : TEXT("NONE"));
        }
    }


    // Runtime ships use runtime Niagara thrusters only.
    // Clear editor preview effects before creating simulation-controlled FX.
    ClearComponentArray(MainEngineEmitters);
    ClearPointLights(MainEngineLights);
    ClearSceneComponentArray(MainEnginePoints);
    // Clear old generated fallback thruster emitters.
    SetThrustersActive(false);
    ClearComponentArray(ThrusterEmitters);
    ClearComponentArray(ThrusterPoints);

    Drive* MainDrive =
        RuntimeShip ? RuntimeShip->GetMainDrive() : nullptr;

    UE_LOG(LogTemp, Log,
        TEXT("[ShipActor] BindRuntimeShip Actor=%s RuntimeShip=%p Ship='%s' NavLightSystems=%d MainDrive=%p DrivePorts=%d"),
        *GetName(),
        RuntimeShip,
        RuntimeShip ? *FString(RuntimeShip->GetName()) : TEXT("NULL"),
        RuntimeShip ? RuntimeShip->navlights.size() : 0,
        MainDrive,
        MainDrive ? MainDrive->NumPorts() : 0);

    if (RuntimeShip)
    {
        // Older visual Blueprints can have empty FX overrides. Preserve any
        // authored assignments, and supply the game's existing exhaust systems.
        if (!bUsePreparedVisual)
        {
            ConfigurePropulsionAssets(MainDrive);
            CreateEngineAudioComponents();
        }
    }
    else
    {
        for (UAudioComponent* Audio : {EngineAudioComponent.Get(),BurnerAudioComponent.Get(),RumbleAudioComponent.Get()})
            if (Audio) Audio->Stop();
    }

    if (bUsePreparedVisual)
    {
        for (ListIter<NavLight> Light = RuntimeShip->navlights; ++Light;)
            if (Light.value()) Light->OnEnabledChanged.BindUObject(this, &AShipActor::RequestNavLightUpdate);
        RequestNavLightUpdate();
    }
    else
    {
        BuildNavLightsFromRuntime();
        BuildMainEnginesFromRuntime();
        BuildThrustersFromRuntime();
    }

    // Build presentation weapon stations from the authoritative design row,
    // then bind live simulation Weapon objects to those stations.
    if (RuntimeShip && RuntimeShip->Design())
    {
        if (!bUsePreparedVisual)
            ConfigureWeaponHardpointsFromShipDef(ANSI_TO_TCHAR(RuntimeShip->Design()->name));
        BindRuntimeWeaponsToMounts();
        ConfigureRuntimeTurretBases();
        RebuildTurretActors();
    }
}


void
AShipActor::UpdateFromRuntimeShip(float DeltaTime)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_ShipPresentation);
    if (!RuntimeShip)
    {
        return;
    }

    // Simulation owns this actor's world pose. Keep the BP visual/VFX children
    // attached to us, but remove an old presentation-region parent if present.
    if (GetAttachParentActor()) DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);

    FVector RuntimeLocation = RuntimeShip->GetLocation();
    if (UGameInstance* GI = GetGameInstance())
        if (USSWRuntimeSubsystem* Runtime = GI->GetSubsystem<USSWRuntimeSubsystem>())
        {
            const double UnitsPerMeter = Runtime->GetPresentationUnitsPerMeter(RuntimeShip->GetRegion());
            if (UnitsPerMeter != GetPresentationUnitsPerMeter())
            {
                SetPresentationUnitsPerMeter(UnitsPerMeter);
                for (UNavLightComponent* Light : NavLights)
                    if (IsValid(Light)) Light->SetGlobalMultipliers(1.f, static_cast<float>(UnitsPerMeter));
            }
            RuntimeLocation = Runtime->GetVisualSpawnLocationForRuntimeShip(RuntimeShip);
        }

    if (RuntimeLocation.ContainsNaN())
    {
        return;
    }

    // Apply location and rotation together after computing the target orientation.

    const FVector LegacyForward =
        RuntimeShip->GetCam().vpn();

    const FVector LegacyRight =
        RuntimeShip->GetCam().vrt();

    const FVector LegacyUp =
        RuntimeShip->GetCam().vup();

    FVector UEForward(
        LegacyForward.Z,
        LegacyForward.X,
        LegacyForward.Y);

    FVector UEUp(
        LegacyUp.Z,
        LegacyUp.X,
        LegacyUp.Y);

    if (!UEForward.Normalize() ||
        !UEUp.Normalize())
    {
        return;
    }

    const FRotator ActorRot =
        FRotationMatrix::MakeFromXZ(
            UEForward,
            UEUp).Rotator();

    const FQuat TargetRotation = ActorRot.Quaternion();
    const FVector CurrentLocation = GetActorLocation();
    // Presentation only: never feed smoothed transforms back into simulation.
    // Spawn/explicit zero-delta placement and teleports must not interpolate.
    constexpr double BlendSeconds = 0.08;
    const double TeleportDistance = 100000.0 * GetPresentationUnitsPerMeter();
    const bool bSnap = !bRuntimeVisualInitialized || DeltaTime <= 0.0f ||
        FVector::DistSquared(CurrentLocation, RuntimeLocation) > FMath::Square(TeleportDistance);
    const double Alpha = bSnap ? 1.0 : 1.0-FMath::Exp(-double(DeltaTime)/BlendSeconds);
    const FVector DisplayLocation = FMath::Lerp(CurrentLocation,RuntimeLocation,Alpha);
    const FQuat DisplayRotation = FQuat::Slerp(GetActorQuat(),TargetRotation,Alpha).GetNormalized();
    if (bRecoveryPresentationHeld)
    {
        HoldRecoveryPresentation();
    }
    else if (bSnap || !CurrentLocation.Equals(DisplayLocation,0.001) ||
        !GetActorQuat().Equals(DisplayRotation,0.000001))
    {
        TInlineComponentArray<UNiagaraComponent*, 16> RelocatedEffects;
        if (FLargeWorldRenderScalar::GetTileFor(CurrentLocation) != FLargeWorldRenderScalar::GetTileFor(DisplayLocation))
        {
            // Move active attached effects with their hull. World-space particles
            // from the departure sector must be discarded before Niagara ticks the arrival tile.
            GetComponents(RelocatedEffects, true);
            const FTransform Before = GetActorTransform();
            const FTransform After(DisplayRotation, DisplayLocation, Before.GetScale3D());
            RelocatedEffects.RemoveAllSwap([&](UNiagaraComponent* Effect)
            {
                if (!Effect->IsActive() || Effect->IsUsingAbsoluteLocation()) return true;
                const FVector Position = Effect->GetComponentLocation();
                return FLargeWorldRenderScalar::GetTileFor(Position) ==
                    FLargeWorldRenderScalar::GetTileFor(After.TransformPosition(Before.InverseTransformPosition(Position)));
            });
            for (UNiagaraComponent* Effect : RelocatedEffects)
                Effect->DeactivateImmediate();
        }
        SetActorLocationAndRotation(DisplayLocation,DisplayRotation,false,nullptr,ETeleportType::TeleportPhysics);
        for (UNiagaraComponent* Effect : RelocatedEffects)
            Effect->Activate(true);
    }
    bRuntimeVisualInitialized = true;

    // Bounded diagnostic for the three opening-scene ships only.
    const FString ProbeName = ANSI_TO_TCHAR(RuntimeShip->GetName());
    if (SteeringProbeSamples < 8 && GetWorld() &&
        (ProbeName == TEXT("Blockade Runner") || ProbeName == TEXT("Kitts") || ProbeName == TEXT("Lovo")))
    {
        const double Now = GetWorld()->GetTimeSeconds();
        if (SteeringProbeTime < 0.0)
        {
            SteeringProbeTime = Now;
            SteeringProbePosition = GetActorLocation();
            SteeringProbeForward = GetActorForwardVector();
        }
        else if (Now - SteeringProbeTime >= 1.0)
        {
            const FVector Travel = GetActorLocation() - SteeringProbePosition;
            const FVector Velocity = RuntimeShip->GetVelocity();
            const FVector Facing = GetActorForwardVector();
            UE_LOG(LogTemp, Display,
                TEXT("[CutsceneSteering] Ship='%s' Dt=%.2f SimVelocity=%s SimHeading=%s SimForwardDot=%.3f WorldTravel=%s ActorForward=%s VisualForwardDot=%.3f TurnDegrees=%.2f Helm=%.3f Compass=%.3f Throttle=%.2f Request=%.2f"),
                *ProbeName, Now - SteeringProbeTime,
                *Velocity.ToString(), *LegacyForward.ToString(),
                FVector::DotProduct(Velocity.GetSafeNormal(), LegacyForward.GetSafeNormal()),
                *Travel.ToString(), *Facing.ToString(),
                FVector::DotProduct(Travel.GetSafeNormal(), Facing),
                FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
                    FVector::DotProduct(SteeringProbeForward, Facing), -1.0, 1.0))),
                RuntimeShip->GetHelmHeading(), RuntimeShip->GetCompassHeading(),
                RuntimeShip->GetThrottle(), RuntimeShip->GetThrottleRequest());
            SteeringProbeTime = Now;
            SteeringProbePosition = GetActorLocation();
            SteeringProbeForward = Facing;
            ++SteeringProbeSamples;
        }
    }

    SyncSurfaceDamage();
    SyncCarriedMissiles();
    SyncHullSkin();
}


void AShipActor::GetCarriedStoreTypes(TArray<FName>& OutTypes) const
{
    OutTypes.Reset();
    for (const auto& Base : NativeWeaponHardpoints)
    {
        const auto* Mount = Cast<UShipWeaponMountComponent>(Base.Get());
        if (!Mount || !Mount->bLoadoutHardpoint) continue;
        const auto* Design = Mount->RuntimeWeapon ? Mount->RuntimeWeapon->Design() : nullptr;
        OutTypes.Add(Design && !Design->primary && Mount->HasCarriedStore() && Mount->IsStoreAvailable()
            ? FName(UTF8_TO_TCHAR(Design->name.data())) : NAME_None);
    }
}

void AShipActor::UpdateSnapshotStores(const TArray<FName>& CarriedStores)
{
    if (bSnapshotStoresInitialized && SnapshotCarriedStores == CarriedStores) return;
    int32 Station = 0;
    for (const auto& Base : NativeWeaponHardpoints)
    {
        auto* Mount = Cast<UShipWeaponMountComponent>(Base.Get());
        if (!Mount || !Mount->bLoadoutHardpoint) continue;
        const FName Type = CarriedStores.IsValidIndex(Station) ? CarriedStores[Station] : NAME_None;
        ++Station;
        if (!Type.IsNone() && !Mount->GetChildActorClass())
            if (const auto* Design = WeaponDesignRegistry::FindLegacy(Type.ToString()))
                Mount->SetChildActorClass(WeaponBlueprintResolver::Resolve(
                    UTF8_TO_TCHAR(Design->model.data()), Type.ToString()));
        if (auto* Store = Mount->GetChildActor()) Store->SetActorHiddenInGame(Type.IsNone());
    }
    SnapshotCarriedStores = CarriedStores;
    bSnapshotStoresInitialized = true;
}

void AShipActor::SyncCarriedMissiles()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_CarriedMissiles);
    // Presentation now follows the actual runtime Weapon->station binding,
    // not incidental array order.
    TArray<UShipWeaponMountComponent*, TInlineAllocator<8>> MissileMounts;

    for (TObjectPtr<USceneComponent>& Base : NativeWeaponHardpoints)
    {
        UShipWeaponMountComponent* Mount = Cast<UShipWeaponMountComponent>(Base.Get());
        if (!Mount || !Mount->bLoadoutHardpoint) continue;
        Mount->UpdateRuntimeStore();
        if (!Mount->RuntimeWeapon) continue;

        const WeaponDesign* Design = Mount->RuntimeWeapon->Design();
        if (!Design || Design->primary)
            continue;

        MissileMounts.Add(Mount);
    }

    while (CarriedMissileMeshes.Num() > MissileMounts.Num())
    {
        if (UStaticMeshComponent* Mesh = CarriedMissileMeshes.Pop())
            Mesh->DestroyComponent();
    }

    // The registered components own their meshes. Resolve the fallback again when
    // creating components because it may be collected between missions.
    UStaticMesh* StoreMesh = CarriedMissileMeshes.Num() < MissileMounts.Num()
        ? LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"))
        : nullptr;

    for (int32 Index = CarriedMissileMeshes.Num(); Index < MissileMounts.Num(); ++Index)
    {
        UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(this);
        if (!Mesh)
        {
            CarriedMissileMeshes.Add(nullptr);
            continue;
        }

        Mesh->SetStaticMesh(StoreMesh);
        Mesh->SetRelativeScale3D(FVector(0.15f, 0.15f, 0.6f));
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCastShadow(false);
        Mesh->RegisterComponent();
        CarriedMissileMeshes.Add(Mesh);
    }

    for (int32 Index = 0; Index < CarriedMissileMeshes.Num(); ++Index)
    {
        UStaticMeshComponent* Mesh = CarriedMissileMeshes[Index];
        UShipWeaponMountComponent* Mount = MissileMounts.IsValidIndex(Index) ? MissileMounts[Index] : nullptr;
        if (!Mesh || !Mount || !Mount->RuntimeWeapon)
        {
            if (Mesh) Mesh->SetVisibility(false);
            continue;
        }

        // Reattach if the runtime loadout changed stations.
        if (Mesh->GetAttachParent() != Mount)
        {
            Mesh->AttachToComponent(Mount, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
            Mesh->SetRelativeLocation(FVector::ZeroVector);
            Mesh->SetRelativeRotation(FRotator::ZeroRotator);
        }

        const bool bVisible = (!HullWeaponRoot || !Mount->GetChildActorClass()) &&
            Mount->HasCarriedStore() && Mount->IsStoreAvailable();
        if (Mesh->IsVisible() != bVisible) Mesh->SetVisibility(bVisible);
    }
}

void AShipActor::BuildNavLightsFromRuntime()
{
    if (HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
    {
        return;
    }

    if (GetName().StartsWith(TEXT("Default__")) ||
        GetName().StartsWith(TEXT("SKEL_")) ||
        GetName().StartsWith(TEXT("REINST_")))
    {
        return;
    }

    UE_LOG(LogTemp, Log,
        TEXT("[ShipActor] BuildNavLightsFromRuntime ENTER Actor='%s' RuntimeShip=%p"),
        *GetName(),
        RuntimeShip);

    ClearNavLightArray(NavLights);
    ClearNavLightVisuals();

    if (!bEnableNavLights)
        return;

    if (!RuntimeShip && !SnapshotVisualDesign)
    {
        UE_LOG(LogTemp, Log,
            TEXT("[ShipActor] BuildNavLightsFromRuntime: RuntimeShip is null Actor='%s'"),
            *GetName());
        return;
    }

    const auto& LightSystems = RuntimeShip ? RuntimeShip->navlights : SnapshotVisualDesign->navlights;
    if (LightSystems.size() <= 0)
    {
        UE_LOG(LogTemp, Log,
            TEXT("[ShipActor] BuildNavLightsFromRuntime: no runtime navlights Actor='%s'"),
            *GetName());
        return;
    }

    for (int32 LightSystemIndex = 0;
        LightSystemIndex < LightSystems.size();
        ++LightSystemIndex)
    {
        NavLight* RuntimeNavLight =
            LightSystems[LightSystemIndex];

        if (!RuntimeNavLight)
        {
            continue;
        }

        if (RuntimeShip)
            RuntimeNavLight->OnEnabledChanged.BindUObject(this, &AShipActor::RequestNavLightUpdate);

        for (int32 BeaconIndex = 0;
            BeaconIndex < RuntimeNavLight->NumBeacons();
            ++BeaconIndex)
        {
            FShipNavLightDef Def;

            const FVector AuthoredOffset =
                RuntimeEmitterLocalPosition(RuntimeNavLight->GetBeaconLocalLocation(BeaconIndex));
            Def.LocalOffset = AuthoredOffset;

            Def.LocalRotation =
                bLegacyEmitterCoordinates ? ConvertLegacyPortRotation(RuntimeNavLight->GetBeaconLocalRotation(BeaconIndex))
                    : RuntimeNavLight->GetBeaconLocalRotation(BeaconIndex);

            Def.Color =
                RuntimeNavLight->GetBeaconColor(BeaconIndex);

            Def.Intensity =
                RuntimeNavLight->GetBeaconIntensity(BeaconIndex);

            Def.Radius =
                RuntimeNavLight->GetBeaconRadius(BeaconIndex);

            const ShipDesign* LightDesign = RuntimeShip ? RuntimeShip->Design() : SnapshotVisualDesign;
            if (LightDesign && (static_cast<uint32>(LightDesign->type) & static_cast<uint32>(CLASSIFICATION::STARSHIPS)))
            {
                Def.Intensity = FMath::Min(Def.Intensity, 120.f);
                Def.Radius = FMath::Min(Def.Radius, 55.f);
            }
            if(LightDesign && FCStringAnsi::Stricmp(LightDesign->name,"Orion")==0 &&
               (Def.Color.R>Def.Color.G*2.0f || Def.Color.G>Def.Color.R*2.0f))
            {
                Def.bHullOccluded=true;
                // These are exterior position beacons, not hangar floodlights.
                Def.Radius=FMath::Min(Def.Radius,60.0f);
            }
            Def.Mode =
                RuntimeNavLight->GetBeaconMode(BeaconIndex);

            Def.BlinkInterval =
                RuntimeNavLight->GetBeaconBlinkInterval(BeaconIndex);

            Def.PhaseOffset =
                RuntimeNavLight->GetBeaconPhaseOffset(BeaconIndex);

            AddRuntimeNavLightComponent(Def, LightSystemIndex);
        }
    }

    RequestNavLightUpdate();
}

FVector AShipActor::FitEmitterToHull(const FVector& LocalPosition, const FVector& LocalOutward)
{
    if (!HullMesh || !HullMesh->GetStaticMesh() || !VFXRoot || LocalOutward.IsNearlyZero())
        return LocalPosition;
    const FTransform& Frame=VFXRoot->GetComponentTransform();
    const FVector Position=Frame.TransformPosition(LocalPosition);
    const FVector Outward=Frame.TransformVector(LocalOutward).GetSafeNormal();
    const double Radius=HullMesh->Bounds.SphereRadius;
    if(Outward.IsNearlyZero() || Radius<=UE_SMALL_NUMBER)return LocalPosition;
    // Query the same cooked triangles used by the simulation. This also works
    // for collision-disabled preview/cutscene hulls, without changing physics state.
    if(!NativeGeometry)NativeGeometry=MakeShared<FNativeShipGeometry>();
    FVector Hit;
    if(!NativeGeometry->ProjectHullPort(*this,Position,Outward,Radius*.30,Hit))return LocalPosition;
    return Frame.InverseTransformPosition(Hit+Outward*FMath::Max(.01,Radius*.0001));
}

FVector AShipActor::FitNavLightToHull(const FVector& LocalPosition, const USceneComponent& Parent, const UStaticMesh* BulbMesh)
{
    if(!NativeGeometry)NativeGeometry=MakeShared<FNativeShipGeometry>();
    const FTransform& Frame=Parent.GetComponentTransform();
    const FVector AuthoredPosition = Frame.TransformPosition(LocalPosition);
    FVector Surface, Normal;
    if (!NativeGeometry->FindHullSurface(*this, AuthoredPosition, Surface, Normal))
        return LocalPosition;
    // Keep the bulb partially seated in the skin, with most of its emissive surface exposed.
    const double BulbRadius=BulbMesh?BulbMesh->GetBounds().BoxExtent.GetMin()*.02:0.0;
    const FVector Radial = (Surface - HullMesh->Bounds.Origin).GetSafeNormal();
    const FVector AuthoredDirection = (AuthoredPosition - Surface).GetSafeNormal();
    // At an edge, lifting along the first triangle's normal can put the bulb
    // behind its neighbour. Verify the final centre against the actual skin.
    for (const FVector& Direction : {Normal, Radial, (Normal + Radial).GetSafeNormal(), AuthoredDirection})
    {
        const double LocalUnitsPerWorldUnit = Frame.InverseTransformVector(Direction).Size();
        if (LocalUnitsPerWorldUnit <= UE_SMALL_NUMBER) continue;
        const FVector Centre = Surface + Direction * (BulbRadius * .8 / LocalUnitsPerWorldUnit);
        FVector Nearest, Outward;
        if (NativeGeometry->FindHullSurface(*this, Centre, Nearest, Outward) &&
            FVector::DotProduct(Centre - Nearest, Outward) > 0 &&
            Frame.InverseTransformVector(Centre - Nearest).Size() <= BulbRadius)
            return Frame.InverseTransformPosition(Centre);
    }
    return Frame.InverseTransformPosition(Surface + Normal * BulbRadius * .8 /
        FMath::Max(Frame.InverseTransformVector(Normal).Size(), UE_SMALL_NUMBER));
}

FVector AShipActor::RuntimeEmitterLocalPosition(const FVector& ImportedPosition, bool bInModelUnits) const
{
    // Remove any import scale before the component hierarchy applies actor/BP scale.
    const ShipDesign* Design = RuntimeShip ? RuntimeShip->Design() : SnapshotVisualDesign;
    const double DesignScale = Design && FMath::Abs(Design->scale) > SMALL_NUMBER
        ? static_cast<double>(Design->scale) : 1.0;
    const FVector UnscaledPosition = bInModelUnits ? ImportedPosition : ImportedPosition / DesignScale;
    const FVector AuthoredPosition = bLegacyEmitterCoordinates
        ? FVector(UnscaledPosition.Z, -UnscaledPosition.X, UnscaledPosition.Y) : UnscaledPosition;
    if (!HullMesh || !VFXRoot)
    {
        return AuthoredPosition;
    }

    // Preserve the existing VFX axis convention and all emitter rotations.
    // Express the offset in the hull's unscaled axes, then let the actual hull
    // transform supply BP mesh/VisualRoot/actor scale and mesh pivot offset.
    const FTransform HullTransform = HullMesh->GetComponentTransform();
    const FTransform FXTransform = VFXRoot->GetComponentTransform();
    if(bLegacyEmitterUsesHullAxes)
    {
        // Confirmed against the replacement Farcaster OBJ/FBX geometry:
        // authored (X,Y,Z) -> UE mesh (X,Z,Y). Apply the hull pose once.
        return FXTransform.InverseTransformPosition(HullTransform.TransformPosition(
            FVector(UnscaledPosition.X,UnscaledPosition.Z,UnscaledPosition.Y)));
    }
    const FVector WorldDirection = FXTransform.GetRotation().RotateVector(AuthoredPosition);
    const FVector HullLocal = HullTransform.GetRotation().UnrotateVector(WorldDirection);
    return FXTransform.InverseTransformPosition(HullTransform.TransformPosition(HullLocal));
}

void AShipActor::BuildMainEnginesFromRuntime()
{
    BuildMainEngineEffects(RuntimeShip ? RuntimeShip->GetMainDrive() : nullptr);
}

void AShipActor::InitializeSnapshotPropulsion(const ShipDesign* Design)
{
    if (!Design) return;
    SnapshotVisualDesign = Design;
    if (HullMesh)
        ApplyFleetRoleMarkings(*HullMesh, Design, nullptr);
    ConfigureWeaponHardpointsFromShipDef(UTF8_TO_TCHAR(Design->name));
    if (PreparedLaunchDesign) ConfigureRuntimeTurretBases();
    RebuildTurretActors();
    const int32 MainIndex = Design->main_drive;
    const Drive* MainDrive = Design->drives.size() > 0
        ? Design->drives[MainIndex >= 0 && MainIndex < Design->drives.size() ? MainIndex : 0] : nullptr;

    ClearComponentArray(MainEngineEmitters);
    ClearPointLights(MainEngineLights);
    ClearSceneComponentArray(MainEnginePoints);
    SetThrustersActive(false);
    ClearComponentArray(ThrusterEmitters);
    ClearComponentArray(ThrusterPoints);
    ConfigurePropulsionAssets(MainDrive);
    BuildNavLightsFromRuntime();
    BuildMainEngineEffects(MainDrive);
    BuildThrusterEffects(Design->thruster);
}

void AShipActor::UpdateSnapshotPropulsion(float DeltaTime, float DrivePower, float Throttle,
    TConstArrayView<uint8> PortBurns, uint32 EnabledNavLights, bool bDriveOnline)
{
    if (SnapshotNavLights != EnabledNavLights)
    {
        SnapshotNavLights = EnabledNavLights;
        RequestNavLightUpdate();
    }
    PresentMainEngineEffects(DeltaTime, bDriveOnline ? DrivePower : 0.f, Throttle, Throttle, bDriveOnline);
    PresentThrusterEffects(FMath::Clamp(DrivePower, 0.0f, 1.0f), nullptr, PortBurns, false);
}

namespace
{
EShipEmpire ExhaustEmpire(const ShipDesign* Design)
{
    if (Design)
        if (const auto* Row=ShipDesignRegistry::Find(Design->name))return Row->ShipEmpire;
    return EShipEmpire::NONE;
}
}

void AShipActor::ConfigurePropulsionAssets(const Drive* MainDrive)
{
    const ShipDesign* Design=RuntimeShip?RuntimeShip->Design():SnapshotVisualDesign;
    const EDriveType Type=MainDrive?MainDrive->GetDriveType():EDriveType::BLUE;
    const FString Path=EnginePlumeTuning::SystemPath(ExhaustEmpire(Design),Type);
    if(auto* Nozzle=LoadObject<UNiagaraSystem>(nullptr,*Path))
    {
        MainEngineEmitterSystem=Nozzle;
        ThrusterTrailSystem=Nozzle;
        ThrusterFlareSystem=Nozzle;
    }
}

void AShipActor::BuildMainEngineEffects(const Drive* MainDrive)
{
    ClearRuntimeMainEngines();
    if (!bEnableMainEngineEmitters) return;
    ConfigurePropulsionAssets(MainDrive);

    if (!MainDrive)
    {
        UE_LOG(LogTemp, Log,
            TEXT("[ShipActor] BuildMainEnginesFromRuntime: no main drive Actor='%s'"),
            *GetName());
        return;
    }

    const int32 PortCount = MainDrive->NumPorts();
    const ShipDesign* VisualDesign = RuntimeShip ? RuntimeShip->Design() : SnapshotVisualDesign;
    // Orion uses a fitted hull in ship-local centimetres. Keep the outer
    // jet origins separate from the luminous faces inside the six throats.
    const USceneComponent* OrionFrame = PortCount == 6
        ? FindComponentByTag<USceneComponent>(TEXT("OrionShipFrame")) : nullptr;
    UStaticMesh* CoreMesh = VisualDesign
        ? LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")) : nullptr;
    UMaterialInterface* CoreMaterial = CoreMesh
        ? LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/M_NavlightEmissive.M_NavlightEmissive")) : nullptr;

    for (int32 i = 0; i < PortCount; ++i)
    {
        USceneComponent* Point =
            NewObject<USceneComponent>(
                this,
                MakeUniqueObjectName(this, USceneComponent::StaticClass(),
                    FName(*FString::Printf(TEXT("RuntimeMainEnginePoint_%d"), i))));

        if (!Point)
        {
            continue;
        }

        Point->SetupAttachment(VFXRoot);
        Point->RegisterComponent();

        const FRotator ExhaustRotation = ConvertLegacyPortRotation(FRotator(0.0f, 180.0f, 0.0f));
        const FVector AuthoredPort = RuntimeEmitterLocalPosition(MainDrive->GetPortLocation(i), bPropulsionPortsInModelUnits);
        Point->SetRelativeLocation(ShouldFitMainEnginePortsToHull()
            ? FitEmitterToHull(AuthoredPort, ExhaustRotation.Vector()) : AuthoredPort);
        Point->SetRelativeRotation(ExhaustRotation);

        RuntimeMainEnginePoints.Add(Point);

        // A small local light keeps the nozzle warm at idle without a thrust jet.
        // Components share the authored engine point; no extra actors or ticking.
        UPointLightComponent* IdleGlow=NewObject<UPointLightComponent>(this);
        IdleGlow->SetupAttachment(Point);
        IdleGlow->SetMobility(EComponentMobility::Movable);
        IdleGlow->SetCastShadows(false);
        const FLinearColor GlowColor=EnginePlumeTuning::Color(ExhaustEmpire(VisualDesign),MainDrive->GetDriveType());
        IdleGlow->SetLightColor(GlowColor);
        IdleGlow->SetIntensity(.5f);
        IdleGlow->SetAttenuationRadius(FMath::Clamp(20.f*float(GetActorScale3D().GetAbsMax())*FMath::Max(.25f,MainDrive->GetPortScale(i)),1.f,12.f));
        IdleGlow->RegisterComponent();
        RuntimeIdleEngineLights.Add(IdleGlow);

        UNiagaraComponent* Emitter =
            NewObject<UNiagaraComponent>(
                this,
                MakeUniqueObjectName(this, UNiagaraComponent::StaticClass(),
                    FName(*FString::Printf(TEXT("RuntimeMainEngineEmitter_%d"), i))));

        if (Emitter)
        {
            Emitter->SetupAttachment(Point);
            Emitter->SetAutoActivate(false);
            Emitter->RegisterComponent();

            Emitter->SetAsset(MainEngineEmitterSystem);
            Emitter->SetRelativeLocation(FVector::ZeroVector);
            // No legacy billboard flare or BP effect multiplier is applied here.
            // Read the nozzle rim in world space, then apply that radius once.
            const FVector WorldPort=Point->GetComponentLocation();
            const FVector Outward=Point->GetForwardVector();
            const double HullRadius=HullMesh && HullMesh->GetStaticMesh()?HullMesh->Bounds.SphereRadius:0.;
            double Separation=0.;
            for(int32 Other=0;Other<PortCount;++Other)if(Other!=i)
            {
                const FVector Local=RuntimeEmitterLocalPosition(MainDrive->GetPortLocation(Other),bPropulsionPortsInModelUnits);
                const double Distance=FVector::Dist(WorldPort,VFXRoot->GetComponentTransform().TransformPosition(Local));
                if(Distance>UE_SMALL_NUMBER && (Separation<=0 || Distance<Separation))Separation=Distance;
            }
            const double Fallback=HullRadius>0?HullRadius*.025:.5;
            const double Limit=EnginePlumeTuning::Radius(0,HullRadius>0?HullRadius*.08:.5,Separation,HullRadius);
            if(!NativeGeometry)NativeGeometry=MakeShared<FNativeShipGeometry>();
            const double Measured=NativeGeometry->NozzleRadius(*this,WorldPort,Outward,Limit);
            const double Radius=EnginePlumeTuning::Radius(Measured,Fallback,Separation,HullRadius);
            if (CoreMesh && CoreMaterial)
            {
                auto* Core = NewObject<UStaticMeshComponent>(this);
                Core->SetupAttachment(Point);
                if (OrionFrame)
                {
                    const FTransform Frame = OrionFrame->GetComponentTransform();
                    const FVector Local = Frame.InverseTransformPosition(WorldPort);
                    const double Y = 8.03 + FMath::Clamp(FMath::RoundToInt((Local.Y-8.03)/7135.7),-1,1)*7135.7;
                    const FVector Socket(-108145.,Y,Local.Z > 950. ? 2928.51 : -1016.98);
                    if (FVector::DistSquared(Local,Socket) < FMath::Square(2500.))
                    {
                        Core->SetRelativeLocation(Point->GetComponentTransform().InverseTransformPosition(
                            Frame.TransformPosition(Socket)));
                    }
                }
                Core->SetStaticMesh(CoreMesh);
                Core->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Core->SetGenerateOverlapEvents(false);
                Core->SetCastShadow(false);
                Core->SetCanEverAffectNavigation(false);
                Core->SetAbsolute(false, false, true);
                // The shallow emissive face uses the same measured nozzle radius
                // as the thrust plume. It stays visible with the drive at idle.
                Core->SetRelativeScale3D(FVector(Radius * .001, Radius * .013, Radius * .013));
                if (auto* GlowMaterial = Core->CreateDynamicMaterialInstance(0, CoreMaterial))
                {
                    GlowMaterial->SetVectorParameterValue(TEXT("GlowColor"), GlowColor);
                    GlowMaterial->SetScalarParameterValue(TEXT("GlowIntensity"), 0.f);
                }
                Core->SetVisibility(false);
                Core->RegisterComponent();
                RuntimeEngineCoreGlows.Add(Core);
            }
            // Rotation/location still follow the ship. World scale avoids applying
            // model-import, Blueprint and actor scales a second time to the flame.
            Emitter->SetAbsolute(false,false,true);
            Emitter->SetRelativeScale3D(FVector(Radius));

            Emitter->Deactivate();

            RuntimeMainEngineEmitters.Add(Emitter);
            RuntimeMainEngineBaseScales.Add(Emitter->GetRelativeScale3D());
        }
    }
}

void AShipActor::ClearRuntimeNavLights()
{
    ClearNavLightArray(NavLights);
    ClearNavLightVisuals();
}

void AShipActor::ClearRuntimeMainEngines()
{
    ClearPointLights(RuntimeIdleEngineLights);
    ClearComponentArray(RuntimeEngineCoreGlows);
    for (UNiagaraComponent* Emitter : RuntimeMainEngineEmitters)
    {
        if (Emitter)
        {
            Emitter->DestroyComponent();
        }
    }

    RuntimeMainEngineEmitters.Empty();
    RuntimeMainEngineBaseScales.Empty();
    NozzleIntensity = 0.f;
    MainEngineVisualPower = 0.f;
    PresentedEnginePower = PresentedEngineThrottleRequest = PresentedEngineThrottle = -1.f;
    PresentedEngineEmissiveBoost = -1.f;

    for (USceneComponent* Point : RuntimeMainEnginePoints)
    {
        if (Point)
        {
            Point->DestroyComponent();
        }
    }

    RuntimeMainEnginePoints.Empty();
}

void AShipActor::UpdateMainEnginesFromRuntime(float DeltaTime)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_MainEnginePresentation);
    if (!RuntimeShip)
    {
        for (UNiagaraComponent* Emitter : RuntimeMainEngineEmitters)
        {
            if (Emitter)
            {
                Emitter->Deactivate();
                Emitter->SetVisibility(false);
                Emitter->SetHiddenInGame(true);
            }
        }

        return;
    }

    Drive* MainDrive =
        RuntimeShip->GetMainDrive();

    if (!MainDrive)
    {
        PresentMainEngineEffects(DeltaTime, 0.f, 0.f, 0.f, false);
        return;
    }

    const float ThrottleRequest =
        (float)RuntimeShip->GetThrottleRequest();

    const float Throttle =
        (float)RuntimeShip->GetThrottle();

    // Deck restraint suppresses drive physics, but engine spool-up is still visible.
    const float SpoolPower = RuntimeShip->GetFlightPhase() == EOPSMode::LOCKED
        ? FMath::Clamp(ThrottleRequest / 100.f, 0.f, 1.f) : 0.f;
    const float RawPower = FMath::Max(SpoolPower, FMath::Clamp(MainDrive->GetVisualPower(),0.0f,1.5f));
    const bool bOnline = !RuntimeShip->IsDead() && !RuntimeShip->IsDying() &&
        DriveGlow::Powered(MainDrive->GetStatus(), MainDrive->IsPowerOn());
    PresentMainEngineEffects(DeltaTime, bOnline ? RawPower : 0.f, ThrottleRequest, Throttle, bOnline);
}

void AShipActor::PresentMainEngineEffects(float DeltaTime, float RawPower, float ThrottleRequest,
    float Throttle, bool bAlive)
{
    if (!bAlive) MainEngineVisualPower = 0.f;
    const float RequestAlpha = EnginePlumeTuning::Power(RawPower);

    constexpr float IdleThreshold = 0.005f;
    const bool bRequested = RequestAlpha > IdleThreshold;

    const float TargetPower =
        bRequested
        ? RequestAlpha
        : 0.0f;

    if (bRequested)
    {
        MainEngineVisualPower =
            FMath::FInterpTo(
                MainEngineVisualPower,
                TargetPower,
                DeltaTime,
                25.0f);
    }
    else
    {
        MainEngineVisualPower =
            FMath::FInterpTo(
                MainEngineVisualPower,
                0.0f,
                DeltaTime,
                40.0f);

        if (MainEngineVisualPower < IdleThreshold)
        {
            MainEngineVisualPower =
                0.0f;
        }
    }

    SimRegion* EngineRegion = RuntimeShip ? RuntimeShip->GetRegion() : nullptr;
    const bool bSurfaceFlight = EngineRegion && EngineRegion->GetTerrain();
    for (UPointLightComponent* Glow : RuntimeIdleEngineLights)
        if (Glow)
        {
            if(Glow->IsVisible()!=bAlive) Glow->SetVisibility(bAlive);
            CullOrbitalShipLight(RuntimeShip, *Glow);
            if (Glow->bHiddenInGame) continue;
            const float Intensity = (.5f + 2.f * FMath::Clamp(MainEngineVisualPower, 0.f, 1.f))
                * (bSurfaceFlight ? .15f : 1.f);
            if(Glow->Intensity!=Intensity) Glow->SetIntensity(Intensity);
        }

    const bool bActive = MainEngineVisualPower > IdleThreshold;

    const bool bCacheParameters = CVarCacheEngineParameters.GetValueOnGameThread() != 0;
    const bool bPowerChanged = !bCacheParameters || PresentedEnginePower != MainEngineVisualPower;
    // Bright particles fill much of the chase view at runway scale and can
    // drive automatic exposure and bounce lighting across the pavement.
    const float EmissiveBoost = bSurfaceFlight
        ? FMath::Lerp(.32f, .85f, MainEngineVisualPower)
        : FMath::Lerp(1.1f, 3.2f, MainEngineVisualPower);
    const bool bEmissiveChanged = !bCacheParameters || PresentedEngineEmissiveBoost != EmissiveBoost;
    const float NextIntensity = DriveGlow::Step(NozzleIntensity, bAlive, MainEngineVisualPower, DeltaTime);
    if (NextIntensity != NozzleIntensity)
    {
        NozzleIntensity = NextIntensity;
        for (UStaticMeshComponent* Core : RuntimeEngineCoreGlows)
        {
            if (!Core) continue;
            if (Core->IsVisible() != (NozzleIntensity > 0.f)) Core->SetVisibility(NozzleIntensity > 0.f);
            if (auto* Material = Cast<UMaterialInstanceDynamic>(Core->GetMaterial(0)))
                Material->SetScalarParameterValue(TEXT("GlowIntensity"), NozzleIntensity);
        }
    }
    const bool bRequestChanged = !bCacheParameters || PresentedEngineThrottleRequest != ThrottleRequest;
    const bool bThrottleChanged = !bCacheParameters || PresentedEngineThrottle != Throttle;

    for (int32 EmitterIndex = 0; EmitterIndex < RuntimeMainEngineEmitters.Num(); ++EmitterIndex)
    {
        UNiagaraComponent* Emitter = RuntimeMainEngineEmitters[EmitterIndex];
        if (!Emitter)
        {
            continue;
        }

        const FVector BaseScale=RuntimeMainEngineBaseScales.IsValidIndex(EmitterIndex)
            ?RuntimeMainEngineBaseScales[EmitterIndex]:FVector::OneVector;
        const FVector DesiredScale=BaseScale*FVector(FMath::Lerp(.30f,1.f,FMath::Clamp(MainEngineVisualPower,0.f,1.f)),1.,1.);
        if(Emitter->GetRelativeScale3D()!=DesiredScale)Emitter->SetRelativeScale3D(DesiredScale);
        if (Emitter->IsVisible() != bActive)
            Emitter->SetVisibility(bActive);
        if (Emitter->bHiddenInGame == bActive)
            Emitter->SetHiddenInGame(!bActive);

        // Niagara queues deferred writes even when the value is unchanged.
        // Keep every real throttle change; never quantize or defer engine spool-up.
        if (bPowerChanged)
        {
            Emitter->SetFloatParameter(TEXT("EnginePower"),MainEngineVisualPower);
            Emitter->SetFloatParameter(TEXT("User.Thrusters_SpawnRate"),650.f*MainEngineVisualPower);
            Emitter->SetFloatParameter(TEXT("User.EnergyCore_SpawnRate"),250.f*MainEngineVisualPower);
        }
        if (bEmissiveChanged)
            Emitter->SetFloatParameter(TEXT("User.Emissive_Boost"), EmissiveBoost);
        if (bRequestChanged)
            Emitter->SetFloatParameter(TEXT("ThrottleRequest"), ThrottleRequest);
        if (bThrottleChanged)
            Emitter->SetFloatParameter(TEXT("Throttle"), Throttle);

        if (bActive)
        {
            if (!Emitter->IsActive())
            {
                Emitter->Activate(true);
            }
        }
        else
        {
            if (Emitter->IsActive())
            {
                Emitter->Deactivate();
            }
        }
    }
    PresentedEnginePower = MainEngineVisualPower;
    PresentedEngineEmissiveBoost = EmissiveBoost;
    PresentedEngineThrottleRequest = ThrottleRequest;
    PresentedEngineThrottle = Throttle;
}

void AShipActor::AddRuntimeNavLightComponent(const FShipNavLightDef& AuthoredDef, int32 SystemIndex)
{
    UStaticMesh* BulbAsset = NavLightBulbMesh;
    if (!BulbAsset)
        BulbAsset = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    FShipNavLightDef Def=AuthoredDef;
    if(VFXRoot)Def.LocalOffset=FitNavLightToHull(Def.LocalOffset,*VFXRoot,BulbAsset);
    UNavLightComponent* NavComp =
        NewObject<UNavLightComponent>(this);

    if (!NavComp)
    {
        return;
    }

    NavComp->RegisterComponent();
    NavComp->AttachToComponent(
        VFXRoot,
        FAttachmentTransformRules::KeepRelativeTransform);

    NavComp->ApplyDefinition(Def);
    NavComp->SetGlobalMultipliers(NavLightIntensityMultiplier,
        NavLightRadiusMultiplier * static_cast<float>(GetPresentationUnitsPerMeter()));
    NavComp->SetRelativeLocation(Def.LocalOffset);
    NavComp->SetRelativeRotation(Def.LocalRotation);

    NavLights.Add(NavComp);
    RuntimeNavLightSystemIndices.Add(SystemIndex);

    UMaterialInterface* BulbMaterial = NavLightBulbMaterial;
    if (!BulbMaterial)
        BulbMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/M_NavlightEmissive.M_NavlightEmissive"));

    UStaticMeshComponent* Bulb = nullptr;
    UMaterialInstanceDynamic* Glow = nullptr;
    if (BulbAsset && BulbMaterial)
    {
        Bulb = NewObject<UStaticMeshComponent>(this);
        Bulb->SetupAttachment(VFXRoot);
        Bulb->SetStaticMesh(BulbAsset);
        Bulb->SetRelativeLocationAndRotation(Def.LocalOffset, Def.LocalRotation);
        Bulb->SetRelativeScale3D(FVector(0.02f));
        Bulb->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Bulb->SetGenerateOverlapEvents(false);
        Bulb->SetCastShadow(false);
        Bulb->SetCanEverAffectNavigation(false);
        Glow = Bulb->CreateDynamicMaterialInstance(0, BulbMaterial);
        if (Glow)
        {
            Glow->SetVectorParameterValue(TEXT("GlowColor"), Def.Color);
            Glow->SetScalarParameterValue(TEXT("GlowIntensity"),
                RunningLightBulbGlow(Def.Intensity, NavLightIntensityMultiplier));
        }
        Bulb->RegisterComponent();
    }
    NavLightBulbMeshes.Add(Bulb);
    NavLightBulbMIDs.Add(Glow);
}

void AShipActor::CreateEngineAudioComponents()
{
    if (!EngineAudioComponent && EngineSoundCue)
    {
        EngineAudioComponent =
            NewObject<UAudioComponent>(this, MakeUniqueObjectName(this, UAudioComponent::StaticClass(), TEXT("EngineAudioComponent")));

        if (EngineAudioComponent)
        {
            EngineAudioComponent->bAutoActivate=false;
            EngineAudioComponent->bAllowSpatialization=false;
            EngineAudioComponent->SetupAttachment(RootComponent);
            EngineAudioComponent->RegisterComponent();
            EngineAudioComponent->SetSound(EngineSoundCue);
            if(UGameInstance* GI=GetGameInstance())
                if(auto* Audio=GI->GetSubsystem<UStarshatterAudioSubsystem>())
                    Audio->RouteAudioComponent(EngineAudioComponent,EStarshatterAudioChannel::Effects);
            EngineAudioComponent->bAutoActivate = false;
            EngineAudioComponent->SetVolumeMultiplier(0.0f);
        }
    }

    if (!BurnerAudioComponent && BurnerSoundCue)
    {
        BurnerAudioComponent =
            NewObject<UAudioComponent>(this, MakeUniqueObjectName(this, UAudioComponent::StaticClass(), TEXT("BurnerAudioComponent")));

        if (BurnerAudioComponent)
        {
            BurnerAudioComponent->SetupAttachment(RootComponent);
            BurnerAudioComponent->RegisterComponent();
            BurnerAudioComponent->SetSound(BurnerSoundCue);
            BurnerAudioComponent->bAutoActivate = false;
            BurnerAudioComponent->SetVolumeMultiplier(0.0f);
        }
    }

    if (!RumbleAudioComponent && RumbleSoundCue)
    {
        RumbleAudioComponent =
            NewObject<UAudioComponent>(this, MakeUniqueObjectName(this, UAudioComponent::StaticClass(), TEXT("RumbleAudioComponent")));

        if (RumbleAudioComponent)
        {
            RumbleAudioComponent->SetupAttachment(RootComponent);
            RumbleAudioComponent->RegisterComponent();
            RumbleAudioComponent->SetSound(RumbleSoundCue);
            RumbleAudioComponent->bAutoActivate = false;
            RumbleAudioComponent->SetVolumeMultiplier(0.0f);
        }
    }
}

void
AShipActor::UpdateEngineAudioFromRuntime(float DeltaTime)
{
    (void)DeltaTime;

    if (!RuntimeShip)
    {
        return;
    }

    Sim* AudioSim=Sim::GetSim();
    if (!AudioSim || AudioSim->GetPlayerShip()!=RuntimeShip)
    {
        if (EngineAudioComponent) EngineAudioComponent->Stop();
        return;
    }

    //-------------------------------------------------------------
    // Resolve main drive safely
    //-------------------------------------------------------------
    Drive* MainDrive =
        RuntimeShip->GetMainDrive();

    if (!MainDrive)
    {
        UE_LOG(LogTemp, VeryVerbose,
            TEXT("[ShipActor::UpdateEngineAudioFromRuntime] No MainDrive Actor='%s' Ship='%hs'"),
            *GetName(),
            RuntimeShip->GetName());

        return;
    }

    //-------------------------------------------------------------
    // Engine audio component
    //-------------------------------------------------------------
    if (!EngineAudioComponent)
    {
        return;
    }

    //-------------------------------------------------------------
    // Runtime visual power
    //-------------------------------------------------------------
    const float SpoolPower = RuntimeShip->GetFlightPhase() == EOPSMode::LOCKED
        ? FMath::Clamp(static_cast<float>(RuntimeShip->GetThrottleRequest()) / 100.f, 0.f, 1.f) : 0.f;
    const float VisualPower = FMath::Max(SpoolPower, MainDrive->GetVisualPower());

    //-------------------------------------------------------------
    // Audio modulation
    //-------------------------------------------------------------
    const float TargetVolume =
        FMath::Clamp(VisualPower, 0.0f, 1.5f);

    const float TargetPitch =
        FMath::Clamp(0.5f + (VisualPower * 0.5f), 0.5f, 2.0f);

    EngineAudioComponent->SetVolumeMultiplier(TargetVolume);
    EngineAudioComponent->SetPitchMultiplier(TargetPitch);

    //-------------------------------------------------------------
    // Ensure playing
    //-------------------------------------------------------------
    if (TargetVolume > KINDA_SMALL_NUMBER)
    {
        if (!EngineAudioComponent->IsPlaying())
        {
            EngineAudioComponent->Play();

            UE_LOG(LogTemp, VeryVerbose,
                TEXT("[ShipActor::UpdateEngineAudioFromRuntime] PLAY Actor='%s' Ship='%hs'"),
                *GetName(),
                RuntimeShip->GetName());
        }
    }
    else
    {
        if (EngineAudioComponent->IsPlaying())
        {
            EngineAudioComponent->Stop();

            UE_LOG(LogTemp, VeryVerbose,
                TEXT("[ShipActor::UpdateEngineAudioFromRuntime] STOP Actor='%s' Ship='%hs'"),
                *GetName(),
                RuntimeShip->GetName());
        }
    }
}

void AShipActor::BuildThrustersFromRuntime()
{
    BuildThrusterEffects(RuntimeShip ? RuntimeShip->GetThruster() : nullptr);
}

void AShipActor::BuildThrusterEffects(const Thruster* RuntimeThruster)
{
    ClearRuntimeThrusters();
    if (!bEnableThrusterEmitters) return;

    if (!RuntimeThruster)
    {
        return;
    }



    UStaticMesh* NozzleMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    const int32 NumPorts = RuntimeThruster->GetNumThrusters();
    const UStaticMesh* Hull = HullMesh ? HullMesh->GetStaticMesh() : nullptr;
    const bool bUseHullPorts = Hull && Hull->GetFName() == ThrusterPortHullName &&
        HullThrusterPortPositions.Num() == NumPorts;

    for (int32 PortIndex = 0; PortIndex < NumPorts; ++PortIndex)
    {
        const FThrusterPort* Port = RuntimeThruster->GetPort(PortIndex);

        if (!Port)
        {
            continue;
        }

        FRuntimeThrusterFX FX;

        const FVector AuthoredPort = bUseHullPorts
            ? RuntimeEmitterLocalPosition(HullThrusterPortPositions[PortIndex], true)
            : RuntimeEmitterLocalPosition(Port->Location, bPropulsionPortsInModelUnits);
        FX.PointName = Port->PointName;
        FX.Direction = Port->Direction;
        FX.Location = Port->Location;
        FX.Rotation = Port->Rotation;
        // These original DEFs specify exhaust direction by port key, without
        // explicit rotation fields. Derive the visual orientation only.
        if (Port->Rotation.IsNearlyZero())
        {
            switch (Port->Direction)
            {
            case EThrusterPortDir::FORE: FX.Rotation = FRotator::ZeroRotator; break;
            case EThrusterPortDir::AFT: FX.Rotation = FRotator(0,180,0); break;
            case EThrusterPortDir::TOP: FX.Rotation = FRotator(90,0,0); break;
            case EThrusterPortDir::BOTTOM: FX.Rotation = FRotator(-90,0,0); break;
            case EThrusterPortDir::LEFT: FX.Rotation = FRotator(0,-90,0); break;
            case EThrusterPortDir::RIGHT: FX.Rotation = FRotator(0,90,0); break;
            default: break;
            }
        }
        FX.PortScale = Port->PortScale;
        FX.FlareScale = Port->FlareScale > 0 ? Port->FlareScale : Port->PortScale;
        FX.TrailScale = Port->TrailScale > 0 ? Port->TrailScale : Port->PortScale;
        FX.AudioMultiplier = Port->AudioMultiplier;
        FX.RuntimePortIndex = PortIndex;

        const FVector PortLocation = bUseHullPorts ? AuthoredPort :
            FitEmitterToHull(AuthoredPort, ConvertLegacyPortRotation(FX.Rotation).Vector());

        const FRotator ExhaustRotation=ConvertLegacyPortRotation(FX.Rotation);
        const FVector WorldPort=VFXRoot->GetComponentTransform().TransformPosition(PortLocation);
        const FVector Outward=VFXRoot->GetComponentTransform().TransformVectorNoScale(ExhaustRotation.Vector()).GetSafeNormal();
        const double HullRadius=HullMesh && HullMesh->GetStaticMesh()?HullMesh->Bounds.SphereRadius:0.;
        const double Maximum=HullRadius>0?HullRadius*.018:.25;
        if(!NativeGeometry)NativeGeometry=MakeShared<FNativeShipGeometry>();
        const double Measured=NativeGeometry->NozzleRadius(*this,WorldPort,Outward,Maximum);
        const double Radius=FMath::Clamp(Measured>0?Measured:(HullRadius>0?HullRadius*.006:.25),.001,Maximum);
        if (NozzleMesh)
        {
            FX.Nozzle=NewObject<UStaticMeshComponent>(this,
                MakeUniqueObjectName(this,UStaticMeshComponent::StaticClass(),TEXT("ThrusterNozzle")),RF_Transient);
            FX.Nozzle->SetupAttachment(VFXRoot);FX.Nozzle->SetStaticMesh(NozzleMesh);
            FX.Nozzle->SetRelativeRotation(ExhaustRotation.Quaternion()*FRotator(90,0,0).Quaternion());
            FX.Nozzle->SetAbsolute(false,false,true);
            FX.Nozzle->SetRelativeScale3D(FVector(Radius/50.,Radius/50.,Radius/100.));
            FX.Nozzle->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            FX.Nozzle->SetGenerateOverlapEvents(false);FX.Nozzle->SetCastShadow(false);
            FX.Nozzle->SetCanEverAffectNavigation(false);FX.Nozzle->RegisterComponent();
            FX.Nozzle->SetWorldLocation(WorldPort-Outward*(Radius*.5));
        }
        // One native Niagara instance per firing port, including flare-only ports.
        // The normalized nozzle asset is shared with engines; short RCS-specific
        // particle lifetimes and speeds distinguish maneuvering pulses.
        if(Port->bShowTrail || Port->bShowFlare)
        {
            auto* Jet=NewObject<UNiagaraComponent>(this);
            Jet->SetAsset(ThrusterTrailSystem);Jet->SetupAttachment(VFXRoot);
            Jet->SetRelativeLocation(PortLocation);Jet->SetRelativeRotation(ExhaustRotation);
            Jet->SetAbsolute(false,false,true);Jet->SetRelativeScale3D(FVector(Radius));
            Jet->SetAutoActivate(false);Jet->SetVisibility(false);Jet->SetHiddenInGame(true);
            Jet->SetVariableFloat(TEXT("User.Thrusters_Life"),.06f);
            Jet->SetVariableFloat(TEXT("User.Thrusters_Speed"),14.f);
            Jet->SetVariableFloat(TEXT("User.EnergyCore_Life"),.05f);
            Jet->SetVariableFloat(TEXT("User.EnergyCore_Speed"),4.f);
            Jet->RegisterComponent();
            if(Port->bShowTrail)FX.Trail=Jet;else FX.Flare=Jet;
        }

        RuntimeThrusterFX.Add(FX);
    }
}

void AShipActor::ClearRuntimeThrusters()
{
    for (FRuntimeThrusterFX& FX : RuntimeThrusterFX)
    {
        if (FX.Nozzle)
        {
            FX.Nozzle->DestroyComponent();
            FX.Nozzle = nullptr;
        }

        if (FX.Flare)
        {
            FX.Flare->DestroyComponent();
            FX.Flare = nullptr;
        }

        if (FX.Trail)
        {
            FX.Trail->DestroyComponent();
            FX.Trail = nullptr;
        }
    }

    RuntimeThrusterFX.Empty();
}

void AShipActor::UpdateThrusterVFXFromRuntime()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_ThrusterPresentation);
    if (!RuntimeShip)
    {
        return;
    }

    Thruster* RuntimeThruster =
        RuntimeShip->GetThruster();

    if (!RuntimeThruster)
    {
        return;
    }

    if (RuntimeThrusterFX.Num() <= 0)
    {
        return;
    }

    // Drive throttle is already normalized to 0..1. Do not substitute velocity:
    // a coasting ship need not be firing its engines.
    Drive* MainDrive = RuntimeShip->GetMainDrive();
    const float DriveBurn = MainDrive && MainDrive->IsPowerOn()
        && MainDrive->GetStatus() > SYSTEM_STATUS::CRITICAL
        ? FMath::Clamp(MainDrive->GetThrottle(), 0.0f, 1.0f) : 0.0f;

    // Maneuvering jets are small, unlike drive exhaust. Keep the entire
    // effect on the player and nearby ships, and resume from the current burn
    // when a distant ship comes back into view.
    bool bCullManeuveringJets = false;
    if (!RuntimeShip->IsPlayer() && CVarCullDistantRCS.GetValueOnGameThread() != 0)
    {
        const UWorld* World = GetWorld();
        const APlayerController* Controller = World && World->IsGameWorld() ? World->GetFirstPlayerController() : nullptr;
        if (Controller && Controller->PlayerCameraManager)
        {
            const double Range = FMath::Max(12000.0, RuntimeShip->GetRadius() * 40.0);
            bCullManeuveringJets = FVector::DistSquared(Controller->PlayerCameraManager->GetCameraLocation(),
                GetActorLocation()) > FMath::Square(Range);
        }
    }

    PresentThrusterEffects(DriveBurn, RuntimeThruster, {}, bCullManeuveringJets);
}

void AShipActor::PresentThrusterEffects(float DriveBurn, const Thruster* RuntimeThruster,
    TConstArrayView<uint8> PortBurns, bool bCullManeuveringJets)
{
    // Visit each cached emitter once, rather than searching the array per port.
    for (FRuntimeThrusterFX& Entry : RuntimeThrusterFX)
    {
        const int32 RuntimePortIndex = Entry.RuntimePortIndex;
        FRuntimeThrusterFX* FX = &Entry;
        // Main-drive exhaust has separate emitters; aft RCS jets are maneuvering ports too.
        const float Burn = RuntimeThruster
            ? FMath::Clamp(RuntimeThruster->GetThrusterBurn(RuntimePortIndex), 0.0f, 1.0f)
            : (PortBurns.IsValidIndex(RuntimePortIndex) ? PortBurns[RuntimePortIndex] / 255.0f : 0.0f);

        // Thruster::ExecTrans already resolves the Fire mask into Port->Burn.
        // Applying another directional test here suppressed rotational jets.
        const float VisualBurn = bCullManeuveringJets ? 0.0f : Burn;
        const float DeadZone = 0.01f;
        const float VisualBurnFiltered = VisualBurn <= DeadZone ? 0.0f
            : FMath::Sqrt(FMath::GetMappedRangeValueClamped(
                FVector2D(DeadZone, 1.0f), FVector2D(0.0f, 1.0f), VisualBurn));

        const bool bActive =
            VisualBurnFiltered > 0.0f;

        const float FinalPortScale=FX->Nozzle?float(FX->Nozzle->GetComponentScale().X*50.):.25f;

        const auto HasExpectedState = [bActive](const UNiagaraComponent* Component)
        {
            return !Component || (Component->IsActive() == bActive &&
                Component->IsVisible() == bActive && Component->bHiddenInGame != bActive);
        };
        if (FX->PresentedBurn == VisualBurnFiltered && FX->PresentedPortScale == FinalPortScale
            && HasExpectedState(FX->Flare) && HasExpectedState(FX->Trail))
            continue;
        FX->PresentedBurn = VisualBurnFiltered;
        FX->PresentedPortScale = FinalPortScale;

        for(UNiagaraComponent* Jet:{FX->Flare,FX->Trail})
        {
            if(!Jet)continue;
            const FVector Shape(FMath::Lerp(.35f,1.f,VisualBurnFiltered),1,1);
            Jet->SetRelativeScale3D(Shape*FinalPortScale);
            Jet->SetVisibility(bActive,true);Jet->SetHiddenInGame(!bActive,true);
            Jet->SetFloatParameter(TEXT("EnginePower"),VisualBurnFiltered);
            Jet->SetFloatParameter(TEXT("User.Emissive_Boost"),FMath::Lerp(1.5f,4.f,VisualBurnFiltered));
            Jet->SetFloatParameter(TEXT("User.Thrusters_SpawnRate"),360.f*VisualBurnFiltered);
            Jet->SetFloatParameter(TEXT("User.EnergyCore_SpawnRate"),140.f*VisualBurnFiltered);
            if(bActive){if(!Jet->IsActive())Jet->Activate(true);}
            else if(Jet->IsActive())Jet->DeactivateImmediate();
        }
    }
}

void AShipActor::DebugFireAllThrusters(float BurnValue)
{
    const Thruster* System=RuntimeShip?RuntimeShip->GetThruster():nullptr;
    if(!System)return;
    TArray<uint8> Burns;Burns.Init(uint8(FMath::RoundToInt(255.f*FMath::Clamp(BurnValue,0.f,1.f))),System->GetNumThrusters());
    PresentThrusterEffects(0,nullptr,Burns,false);
}

void AShipActor::HoldRecoveryPresentation()
{
    if (!bRecoveryPresentationHeld)
    {
        RecoveryPresentationPose=GetActorTransform();
        bRecoveryPresentationHeld=true;
    }
    // Presentation only: do not feed the held pose into legacy docking physics.
    SetActorTransform(RecoveryPresentationPose,false,nullptr,ETeleportType::TeleportPhysics);
}

void AShipActor::SyncSurfaceDamage()
{
    if(!RuntimeShip || !RuntimeShip->Design() || !HullMesh)return;
    const double Max=RuntimeShip->Design()->integrity;
    const float Damage=Max>0 ? FMath::Clamp(float(1.-RuntimeShip->GetIntegrity()/Max),0.f,1.f) : 0.f;
    if(Damage==PresentedHullDamage)return;
    PresentedHullDamage=Damage;
    // Per-primitive shader data avoids material instances or per-frame parameter writes.
    HullMesh->SetCustomPrimitiveDataFloat(0,Damage);
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFighterFinishTest, "Starshatter.Fighter.TwoTonePaint",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFighterFinishTest::RunTest(const FString&)
{
    int32 Next=1;
    for (const auto& Pack : FighterPaint::Packs)
    {
        TestEqual(TEXT("Consecutive paint pack"), Pack.First, Next);
        int32 Total=0;
        for (;Next<=Pack.Last;++Next)
        {
            if (!TestTrue(TEXT("Valid paint ID"),Next<=int32(UE_ARRAY_COUNT(FighterPaint::Finishes)))) return false;
            const auto& Paint=FighterPaint::Finishes[Next-1];
            TestTrue(TEXT("Distinct saved finish"), FighterPaint::FindFinish(Paint.Label)==&Paint);
            Total+=Paint.Credits;
        }
        TestEqual(TEXT("Suggested bundle credit price"),Pack.Suggested,25*FMath::RoundToInt32(Total*.8/25));
    }
    TestEqual(TEXT("All 108 Fighter Attack paints"),Next,109);
    FLinearColor Pink, Gold;
    TestTrue(TEXT("Chew Toy primary"),FighterPaint::Decode(TEXT("FF5599"),Pink));
    TestTrue(TEXT("Chew Toy secondary"),FighterPaint::Decode(TEXT("FFED77"),Gold));
    TestFalse(TEXT("Reject truncated paint"),FighterPaint::Decode(TEXT("FF55"),Pink));
    TestFalse(TEXT("Reject invalid paint"),FighterPaint::Decode(TEXT("XY5599"),Pink));
    TestTrue(TEXT("Decode to linear space"),Pink.Equals(FLinearColor(1.f,.09084f,.31855f),.0001f));
    TestTrue(TEXT("Trim independent from hull"),Gold.Equals(FLinearColor(1.f,.84687f,.18447f),.0001f));
    return true;
}
#endif
