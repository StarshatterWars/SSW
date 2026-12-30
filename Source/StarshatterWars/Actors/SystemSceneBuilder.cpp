/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (c) 2025-2026. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         SystemSceneBuilder.cpp
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    Runtime builder for a star system scene.

    Uses live runtime StarSystem data from StarSystemRegistry and anchors
    the primary star at the builder origin. Planets and moons update every tick.
*/

#include "SystemSceneBuilder.h"
#include "Engine/ScopedMovementUpdate.h"
#if WITH_EDITOR
#include "MaterialShared.h"
#include "ShaderCore.h"
#endif
#include "JanekSurfaceGrade.h"
#include "JanekRunwayClearanceComponent.h"
#include "HAL/IConsoleManager.h"
#include "WorldScapeRoot.h"
#include "Containers/Ticker.h"
#include "WSClimateTable.h"
#include "PlanetSettlements.h"
#include "HyperForest.h"
#include "HyperPlanetClimate.h"
#include "HeightMapVolume.h"
#include "FoliageMaskVolume.h"
#include "TerrainRegion.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/UnrealType.h"
#include "EngineUtils.h"

#include "SystemUtils.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "StarSystemRegistry.h"
#include "Starshatter.h"
#include "OfflineCutsceneExport.h"
#include "Mission.h"
#include "Sim.h"
#include "SimRegion.h"
#include "SystemUtils.h"

#include "StarSystem.h"
#include "Orbital.h"
#include "OrbitalBody.h"
#include "Graphic.h" // Complete Graphic type for Body->Rep()->Location() in Phase 9 projection
#include "OrbitalRegion.h"
#include "PlanetActor.h"
#include "GasGiantActor.h"
#include "TrellisPlanetActor.h"

#include "Components/SkyLightComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"

#include "Misc/PackageName.h"

#include "Engine/SkyLight.h"
#include "Engine/GameInstance.h"
#include "Engine/DirectionalLight.h"
#include "Engine/TextureCube.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"

ASystemSceneBuilder::ASystemSceneBuilder()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = true;
    PrimaryActorTick.TickInterval = 0.0f;

    SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
    SceneRoot->SetMobility(EComponentMobility::Movable);
    RootComponent = SceneRoot;

    // ----------------------------------------------------
    // DEFAULT ACTOR CLASSES (fallbacks if not set in editor)
    // ----------------------------------------------------
    PlanetActorClass = APlanetActor::StaticClass();
    TerranPlanetActorClass = APlanetActor::StaticClass();
    BarrenPlanetActorClass = APlanetActor::StaticClass();
    IcePlanetActorClass = APlanetActor::StaticClass();
    VolcanicPlanetActorClass = APlanetActor::StaticClass();
    MoonActorClass = APlanetActor::StaticClass();

    // Gas giant should stay its own class
    GasGiantPlanetActorClass = AGasGiantActor::StaticClass();

    bBuildOnBeginPlay = false;
    DataSource = ESystemSceneSource::Galaxy;
}

void ASystemSceneBuilder::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);

#if WITH_EDITOR
    if (bRebuildInEditor && !HasAnyFlags(RF_ClassDefaultObject))
    {
        BuildSystemScene();
    }
#endif
}

void ASystemSceneBuilder::BeginPlay()
{
    Super::BeginPlay();

    if (bEnableDebugLogs)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] BeginPlay Builder=%s TickEnabled=%s DataSource=%d TargetGalaxy='%s' TargetSystem='%s' ScaleMode=%d"),
            *GetName(),
            PrimaryActorTick.bCanEverTick ? TEXT("true") : TEXT("false"),
            (int32)DataSource,
            *TargetGalaxyName,
            *TargetSystemName,
            (int32)ScaleSettings.ScaleMode);
    }

    if (bBuildOnBeginPlay)
    {
        BuildSystemScene();
    }

    bAnimateBodies = false;

    SpawnSkyLight();

    // Do NOT spawn directional light when using custom planet material lighting.
    // DirectionalLight creates a global terminator that fights per-planet LightDirection.
    // SpawnDirectionalLight();
}

void ASystemSceneBuilder::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);

    // Axial presentation follows the legacy universe clock independently of the
    // optional compressed-orbit animation. Roots and runway anchors stay fixed.
    RefreshRuntimeBodyRotations();
    ++TickCounter;
    DebugTickAccumulator += DeltaTime;

    if (bAnimateBodies)
    {
        RefreshRuntimeBodyTransforms();
    }

    const bool bShouldLogThisTick =
        bEnableDebugLogs &&
        (bLogEveryTick || (DebugLogIntervalSeconds > 0.0f && DebugTickAccumulator >= DebugLogIntervalSeconds));

    if (bShouldLogThisTick)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] Tick #%d DeltaTime=%.4f TrackedBodies=%d ActorMap=%d SpawnedBodies=%d"),
            TickCounter,
            DeltaTime,
            RuntimeBodyMap.Num(),
            BodyActorMap.Num(),
            SpawnedBodies.Num());

        LogTrackedBodies(TEXT("Tick"));
        DebugTickAccumulator = 0.0f;
    }
}

void ASystemSceneBuilder::BuildSystemScene()
{
    if (bEnableDebugLogs)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] BuildSystemScene called: DataSource=%d TargetGalaxy='%s' TargetSystem='%s' ScaleMode=%d"),
            (int32)DataSource,
            *TargetGalaxyName,
            *TargetSystemName,
            (int32)ScaleSettings.ScaleMode);
    }

    if (!GetWorld())
    {
        UE_LOG(LogTemp, Warning, TEXT("[SystemSceneBuilder] BuildSystemScene: World is null"));
        return;
    }

    // Resolve first: never destroy a working scene if legacy data is not ready.
    StarSystem* RuntimeSystem = ResolveRuntimeSystem();
    if (!RuntimeSystem)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] BuildSystemScene: no runtime system resolved"));
        return;
    }

    if (bDestroyPreviousBodiesOnBuild)
    {
        ClearSpawnedBodies();
    }

    LastResolvedName = ANSI_TO_TCHAR(RuntimeSystem->GetName());

    if (bEnableDebugLogs)
    {
        LogRuntimeSystemSummary(RuntimeSystem);
    }

    BuildFromRuntimeSystem(RuntimeSystem);
}

float ASystemSceneBuilder::ConvertOrbitKmToSceneUnits(float OrbitKm, bool bIsMoonOrbit) const
{
    if (ScaleSettings.ScaleMode == ESystemSceneScaleMode::LegacyCinematic)
    {
        const float UnitsPerKm = bIsMoonOrbit
            ? ScaleSettings.LegacyMoonUnitsPerKm
            : ScaleSettings.LegacyUnitsPerKm;

        return FMath::Min(
            OrbitKm * UnitsPerKm,
            ScaleSettings.LegacyMaxOrbitUnits);
    }

    float Units = 0.0f;

    if (ScaleSettings.bUseLogOrbitScaling)
    {
        Units = USystemUtils::OrbitKmToSceneUnitsLog(
            OrbitKm,
            ScaleSettings.MinOrbitKm,
            ScaleSettings.MaxOrbitKm,
            ScaleSettings.MinOrbitUnits,
            ScaleSettings.MaxOrbitUnits);
    }
    else
    {
        Units = USystemUtils::OrbitKmToSceneUnitsClamped(
            OrbitKm,
            ScaleSettings.OrbitUnitsPerMillionKm,
            ScaleSettings.MinOrbitUnits,
            ScaleSettings.MaxOrbitUnits);
    }

    if (bIsMoonOrbit)
    {
        Units *= ScaleSettings.MoonOrbitMultiplier;
    }

    return Units;
}

void ASystemSceneBuilder::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    ClearSpawnedBodies();
    Super::EndPlay(EndPlayReason);
}

void ASystemSceneBuilder::ClearSpawnedBodies()
{
    EndMissionSpace();
    if (bEnableDebugLogs)
    {
        UE_LOG(LogTemp, Display,
            TEXT("[SystemSceneBuilder] ClearSpawnedBodies Actors=%d Bodies=%d Regions=%d RuntimeBodyMap=%d BodyActorMap=%d"),
            SpawnedActors.Num(),
            SpawnedBodies.Num(),
            SpawnedRegions.Num(),
            RuntimeBodyMap.Num(),
            BodyActorMap.Num());
    }

    // ----------------------------------------------------
    // RESET CUTSCENE SCALES FIRST
    // ----------------------------------------------------
    ResetTemporaryCutsceneBodyScales();

    // ----------------------------------------------------
    // Destroy spawned actors
    // ----------------------------------------------------
    for (AActor* Spawned : SpawnedActors)
    {
        if (IsValid(Spawned))
        {
            Spawned->Destroy();
        }
    }

    // ----------------------------------------------------
    // Clear containers
    // ----------------------------------------------------
    SpawnedActors.Empty();
    SpawnedBodies.Empty();
    SpawnedRegions.Empty();
    GasCoreBaseRotations.Empty();
    RuntimeBodyMap.Empty();
    BodyActorMap.Empty();
}

bool ASystemSceneBuilder::ResolveStarSystemRow(FStarSystem& OutRow) const
{
    UStarshatterEnvironmentSubsystem* Env = GetEnvironmentSubsystem();
    if (!Env)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] ResolveStarSystemRow: Environment subsystem is null"));
        return false;
    }

    const FStarSystem* Found = Env->FindStarSystemByName(TargetSystemName);
    if (!Found)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] ResolveStarSystemRow: no match for '%s'"),
            *TargetSystemName);
        return false;
    }

    OutRow = *Found;
    return true;
}

bool ASystemSceneBuilder::ResolveGalaxyRow(FS_Galaxy& OutRow) const
{
    UStarshatterEnvironmentSubsystem* Env = GetEnvironmentSubsystem();
    if (!Env)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] ResolveGalaxyRow: Environment subsystem is null"));
        return false;
    }

    const FS_Galaxy* Found = Env->FindGalaxyByName(TargetGalaxyName);
    if (!Found)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] ResolveGalaxyRow: no match for '%s'"),
            *TargetGalaxyName);
        return false;
    }

    OutRow = *Found;
    return true;
}

StarSystem* ASystemSceneBuilder::ResolveRuntimeSystem() const
{
    FString ResolvedName;

    if (DataSource == ESystemSceneSource::Galaxy)
    {
        ResolvedName = TargetGalaxyName;
    }
    else
    {
        ResolvedName = TargetSystemName;
    }

    if (ResolvedName.IsEmpty())
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] ResolveRuntimeSystem: target name is empty"));
        return nullptr;
    }

    StarSystem* RuntimeSystem = StarSystemRegistry::Find(ResolvedName);
    if (!RuntimeSystem)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] ResolveRuntimeSystem: runtime system not found for '%s'"),
            *ResolvedName);
        return nullptr;
    }

    return RuntimeSystem;
}

OrbitalBody* ASystemSceneBuilder::ResolvePrimaryStar(StarSystem* RuntimeSystem) const
{
    if (!RuntimeSystem)
    {
        return nullptr;
    }

    List<OrbitalBody>& Bodies = RuntimeSystem->GetBodies();
    ListIter<OrbitalBody> StarIter = Bodies;

    while (++StarIter)
    {
        OrbitalBody* StarBody = StarIter.value();
        if (StarBody)
        {
            return StarBody;
        }
    }

    return nullptr;
}

void ASystemSceneBuilder::BuildFromRuntimeSystem(StarSystem* RuntimeSystem)
{
    if (!RuntimeSystem)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] BuildFromRuntimeSystem: RuntimeSystem is null"));
        return;
    }

    RuntimeSystem->ExecFrame();

    OrbitalBody* PrimaryStar = ResolvePrimaryStar(RuntimeSystem);
    if (!PrimaryStar)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] BuildFromRuntimeSystem: no primary star found in '%s'"),
            ANSI_TO_TCHAR(RuntimeSystem->GetName()));
        return;
    }

    const FVector StarAnchorWorldLocation = GetActorLocation();
    const FVector PrimaryStarRuntimeLocation = PrimaryStar->Location();

    if (bEnableDebugLogs)
    {
        UE_LOG(LogTemp, Display,
            TEXT("[SystemSceneBuilder] Building runtime system '%s' primary star '%s' anchored at %s RuntimeStarLoc=%s ScaleMode=%d"),
            ANSI_TO_TCHAR(RuntimeSystem->GetName()),
            ANSI_TO_TCHAR(PrimaryStar->GetName()),
            *StarAnchorWorldLocation.ToString(),
            *PrimaryStarRuntimeLocation.ToString(),
            (int32)ScaleSettings.ScaleMode);
    }

    AActor* StarActor = nullptr;
    BuildRuntimeStar(
        PrimaryStar,
        StarAnchorWorldLocation,
        nullptr,
        StarActor);

    ListIter<OrbitalBody> PlanetIter = PrimaryStar->Satellites();
    while (++PlanetIter)
    {
        OrbitalBody* PlanetBody = PlanetIter.value();
        if (!PlanetBody)
        {
            continue;
        }

        BuildRuntimePlanet(
            PlanetBody,
            StarAnchorWorldLocation,
            PrimaryStarRuntimeLocation,
            StarActor);
    }

    if (bEnableDebugLogs)
    {
        LogTrackedBodies(TEXT("PostBuild"));
    }

    if (ScaleSettings.ScaleMode == ESystemSceneScaleMode::PreviewCompressed)
    {
        FocusPlayerCameraOnSpawnedBodies();
    }
}

void ASystemSceneBuilder::BuildRuntimeStar(
    OrbitalBody* StarBody,
    const FVector& StarAnchorWorldLocation,
    AActor* ParentActor,
    AActor*& OutStarActor)
{
    OutStarActor = nullptr;

    if (!StarBody)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] BuildRuntimeStar: StarBody is null"));
        return;
    }

    const FString StarName = ANSI_TO_TCHAR(StarBody->GetName());
    const float RadiusUnits = ConvertStarRadiusKmToSceneUnits(
        StarBody->Radius() > 0.0 ? (float)StarBody->Radius() : 696340.0f);

    AActor* StarActor = SpawnBodyActor(
        StarActorClass,
        StarName,
        StarAnchorWorldLocation,
        RadiusUnits,
        ParentActor,
        false,
        true);

    OutStarActor = StarActor;
    if (StarActor)
    {
        // The star's render-only meshes use stellar scale and offset flare pivots.
        // The system light is separate, so these meshes do not need distance fields.
        TInlineComponentArray<UStaticMeshComponent*> StarMeshes(StarActor);
        for (UStaticMeshComponent* Mesh : StarMeshes)
            Mesh->SetAffectDistanceFieldLighting(false);
    }

    RegisterSpawnedBody(
        StarName,
        StarActor,
        ParentActor,
        false,
        false,
        StarAnchorWorldLocation,
        RadiusUnits,
        0.0f);

    TrackRuntimeBody(StarName, StarBody, StarActor);

    if (bEnableDebugLogs)
    {
        UE_LOG(LogTemp, Display,
            TEXT("[SystemSceneBuilder] STAR '%s' RuntimeLoc=%s SceneLoc=%s RadiusKm=%.2f RadiusUnits=%.2f Actor=%s"),
            *StarName,
            *StarBody->Location().ToString(),
            *StarAnchorWorldLocation.ToString(),
            StarBody->Radius(),
            RadiusUnits,
            *GetNameSafe(StarActor));
    }
}

void ASystemSceneBuilder::BuildRuntimePlanet(
    OrbitalBody* PlanetBody,
    const FVector& StarAnchorWorldLocation,
    const FVector& PrimaryStarRuntimeLocation,
    AActor* ParentActor)
{
    if (!PlanetBody)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] BuildRuntimePlanet: PlanetBody is null"));
        return;
    }

    const FString PlanetName = ANSI_TO_TCHAR(PlanetBody->GetName());

    FVector RuntimeOffsetKm =
        PlanetBody->Location() - PrimaryStarRuntimeLocation;

    if (ScaleSettings.bRuntimeLocationsAreMeters)
    {
        RuntimeOffsetKm /= 1000.0f;
    }

    const FVector SceneOffset =
        ConvertRuntimeOffsetToSceneOffset(RuntimeOffsetKm, false);

    const FVector PlanetWorldLocation =
        StarAnchorWorldLocation + SceneOffset;

    const EPlanetType PlanetType =
        ResolvePlanetTypeFromData(PlanetName, false);

    const FPlanet* PlanetData = nullptr;

    if (UStarshatterEnvironmentSubsystem* Env = GetEnvironmentSubsystem())
    {
        PlanetData = Env->FindPlanetMapByName(PlanetName);
    }

    float PlanetRadiusMeters =
        PlanetBody->Radius() > 0.0f
        ? static_cast<float>(PlanetBody->Radius())
        : 2000000.0f;

    if (PlanetData && PlanetData->Radius > 0.0)
    {
        PlanetRadiusMeters = static_cast<float>(PlanetData->Radius);
    }

    float RadiusUnits =
        ConvertPlanetRadiusToSceneUnits(PlanetRadiusMeters);

    if (PlanetType == EPlanetType::GasGiant)
    {
        RadiusUnits = FMath::Clamp(
            RadiusUnits,
            ScaleSettings.MinGasGiantScaleUnits,
            ScaleSettings.MaxGasGiantScaleUnits);
    }

    UE_LOG(LogTemp, Display,
        TEXT("[PlanetRadius] %s Type=%d RadiusMeters=%.2f RadiusUnits=%.2f"),
        *PlanetName,
        (int32)PlanetType,
        PlanetRadiusMeters,
        RadiusUnits);

    const float OrbitRadiusUnits =
        ConvertOrbitKmToSceneUnits((float)RuntimeOffsetKm.Size(), false);

    if (bSpawnOrbitActors && OrbitActorClass && OrbitRadiusUnits > 0.0f)
    {
        SpawnOrbitActor(
            PlanetName,
            StarAnchorWorldLocation,
            OrbitRadiusUnits,
            ParentActor);
    }

    TSubclassOf<AActor> ResolvedClass = nullptr;

    if (PlanetType == EPlanetType::GasGiant && GasGiantPlanetActorClass)
    {
        ResolvedClass = GasGiantPlanetActorClass;
    }
    else
    {
        ResolvedClass = ResolvePlanetActorClass(PlanetType, false);
    }

    if (PlanetName.TrimStartAndEnd().Equals(TEXT("Janek"), ESearchCase::IgnoreCase))
    {
        if (UClass* JanekClass = LoadClass<AActor>(nullptr,
            TEXT("/Game/Models/Universe/BP_Janek.BP_Janek_C")))
            ResolvedClass = JanekClass;
    }

    const bool bIsTrellis = PlanetName.TrimStartAndEnd().Equals(TEXT("Trellis"), ESearchCase::IgnoreCase);
    if (bIsTrellis)
    {
        UClass* TrellisClass = TrellisPlanetActorClass.LoadSynchronous();
        if (TrellisClass && TrellisClass->IsChildOf(AGasGiantActor::StaticClass()))
        {
            ResolvedClass = TrellisClass;
            if (!TrellisClass->IsChildOf(ATrellisPlanetActor::StaticClass()))
            {
                UE_LOG(LogTemp, Warning, TEXT("[TrellisVisual] Reparent BP_Trellis to TrellisPlanetActor to enable its dedicated ring controller."));
            }
            UE_LOG(LogTemp, Display, TEXT("[TrellisVisual] Using %s"), *TrellisClass->GetPathName());
        }
        else
        {
            UE_LOG(LogTemp, Error, TEXT("[TrellisVisual] Failed to load BP_Trellis as GasGiantActor: %s"),
                *TrellisPlanetActorClass.ToSoftObjectPath().ToString());
        }
    }

    AActor* PlanetActor = SpawnBodyActor(
        ResolvedClass,
        PlanetName,
        PlanetWorldLocation,
        RadiusUnits,
        ParentActor,
        false,
        false);

    if (!PlanetActor)
    {
        return;
    }

    const FVector RawLightDir =
        (StarAnchorWorldLocation - PlanetWorldLocation).GetSafeNormal();

    const FVector CorrectedLightDir(
        -RawLightDir.Z,
        RawLightDir.Y,
        RawLightDir.X);

    if (AGasGiantActor* Gas = Cast<AGasGiantActor>(PlanetActor))
    {
        // Apply before DEF settings: empty/missing ring data cannot disable Trellis.
        if (bIsTrellis) Gas->bForceRings = true;
        Gas->SetPlanetRadius(RadiusUnits);
        Gas->SetLightDirection(CorrectedLightDir);
        if (bIsTrellis) Gas->SetRingMaterialByName(TEXT("Ring2"));

        if (PlanetData)
        {
            Gas->SetGasGiantMaterialByName(PlanetData->Texture);

            const bool bHasRing =
                !PlanetData->Ring.TrimStartAndEnd().IsEmpty() &&
                PlanetData->Minrad > 0.0 &&
                PlanetData->Maxrad > PlanetData->Minrad &&
                PlanetData->Radius > 0.0;
            if (bHasRing)
            {
                const float InnerUnits =
                    RadiusUnits * static_cast<float>(PlanetData->Minrad);

                const float OuterUnits =
                    RadiusUnits * static_cast<float>(PlanetData->Maxrad);

                Gas->InnerRingRadius = InnerUnits;
                Gas->OuterRingRadius = OuterUnits;
                Gas->RingPosition = 0.0f;
                Gas->SetRingMaterialByName(PlanetData->Ring);
                Gas->ApplyRingRadiusSettings();

                UE_LOG(LogTemp, Warning,
                    TEXT("[SystemSceneBuilder] GasGiant Ring '%s' Ring='%s' MinradRatio=%.3f MaxradRatio=%.3f RadiusUnits=%.2f InnerUnits=%.2f OuterUnits=%.2f"),
                    *PlanetName,
                    *PlanetData->Ring,
                    PlanetData->Minrad,
                    PlanetData->Maxrad,
                    RadiusUnits,
                    InnerUnits,
                    OuterUnits);
            }
            else
            {
                Gas->InnerRingRadius = 0.0f;
                Gas->OuterRingRadius = 0.0f;
                Gas->RingPosition = 0.0f;
                Gas->ApplyRingRadiusSettings();

                UE_LOG(LogTemp, Warning,
                    TEXT("[SystemSceneBuilder] GasGiant Ring Disabled '%s' Ring='%s' Minrad=%.2f Maxrad=%.2f Radius=%.2f"),
                    *PlanetName,
                    *PlanetData->Ring,
                    PlanetData->Minrad,
                    PlanetData->Maxrad,
                    PlanetData->Radius);
            }

            UE_LOG(LogTemp, Warning,
                TEXT("[SystemSceneBuilder] GasGiant '%s' TextureSelector='%s'"),
                *PlanetName,
                *PlanetData->Texture);
        }

        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] GasGiant '%s' LightDir=%s"),
            *PlanetName,
            *CorrectedLightDir.ToString());
    }
    else if (APlanetActor* PlanetVisual = Cast<APlanetActor>(PlanetActor))
    {
        PlanetVisual->SetLightDirection(CorrectedLightDir);

        if (PlanetData)
        {
            auto LoadTex = [](const FString& Name) -> UTexture2D*
                {
                    if (Name.IsEmpty())
                    {
                        return nullptr;
                    }

                    const FString Path = FString::Printf(
                        TEXT("/Game/GameData/Galaxy/PlanetMaterials/%s.%s"),
                        *Name,
                        *Name);

                    return LoadObject<UTexture2D>(nullptr, *Path);
                };

            PlanetVisual->SetPlanetTextures(
                LoadTex(PlanetData->Texture),
                LoadTex(PlanetData->Gloss),
                LoadTex(PlanetData->Lights));
        }
    }

    RegisterSpawnedBody(
        PlanetName,
        PlanetActor,
        ParentActor,
        false,
        false,
        PlanetWorldLocation,
        RadiusUnits,
        OrbitRadiusUnits);

    TrackRuntimeBody(
        PlanetName,
        PlanetBody,
        PlanetActor);

    if (bSpawnRegionActors)
    {
        BuildRuntimeRegionForBody(
            PlanetName,
            PlanetWorldLocation,
            PlanetActor,
            RadiusUnits,
            false);
    }

    ListIter<OrbitalBody> MoonIter =
        PlanetBody->Satellites();

    while (++MoonIter)
    {
        OrbitalBody* MoonBody = MoonIter.value();

        if (!MoonBody)
        {
            continue;
        }

        BuildRuntimeMoon(
            MoonBody,
            PlanetBody,
            StarAnchorWorldLocation,
            PrimaryStarRuntimeLocation,
            PlanetActor);
    }
}

void ASystemSceneBuilder::BuildRuntimeMoon(
    OrbitalBody* MoonBody,
    OrbitalBody* ParentPlanetBody,
    const FVector& StarAnchorWorldLocation,
    const FVector& PrimaryStarRuntimeLocation,
    AActor* ParentActor)
{
    if (!MoonBody)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] BuildRuntimeMoon: MoonBody is null"));
        return;
    }

    if (!ParentPlanetBody)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] BuildRuntimeMoon: ParentPlanetBody is null for moon '%s'"),
            ANSI_TO_TCHAR(MoonBody->GetName()));
        return;
    }

    const FString MoonName = ANSI_TO_TCHAR(MoonBody->GetName());

    const FVector ParentWorldLocation =
        ParentActor ? ParentActor->GetActorLocation() : StarAnchorWorldLocation;

    FVector RuntimeOffsetKm =
        MoonBody->Location() - ParentPlanetBody->Location();

    if (ScaleSettings.bRuntimeLocationsAreMeters)
    {
        RuntimeOffsetKm /= 1000.0f;
    }

    const FVector SceneOffset =
        ConvertRuntimeOffsetToSceneOffset(RuntimeOffsetKm, true);

    const FVector MoonWorldLocation =
        ParentWorldLocation + SceneOffset;

    float MoonRadiusMeters =
        MoonBody->Radius() > 0.0f
        ? static_cast<float>(MoonBody->Radius())
        : 500000.0f;

    if (MoonRadiusMeters > 0.0f && MoonRadiusMeters < 100000.0f)
    {
        MoonRadiusMeters *= 1000.0f;
    }

    const float RawRadiusUnits =
        ConvertPlanetRadiusToSceneUnits(MoonRadiusMeters);

    const float RadiusUnits =
        FMath::Clamp(
            RawRadiusUnits,
            ScaleSettings.MinMoonScaleUnits,
            ScaleSettings.MaxMoonScaleUnits);

    const float OrbitRadiusUnits =
        ConvertOrbitKmToSceneUnits(RuntimeOffsetKm.Size(), true);

    if (bSpawnOrbitActors && OrbitActorClass && OrbitRadiusUnits > 0.0f)
    {
        SpawnOrbitActor(
            MoonName,
            ParentWorldLocation,
            OrbitRadiusUnits,
            ParentActor);
    }

    const EPlanetType PlanetType =
        ResolvePlanetTypeFromData(MoonName, true);

    FString TextureName = ANSI_TO_TCHAR(MoonBody->GetTextureName());
    TextureName.ReplaceInline(TEXT("\\"), TEXT("/"));
    TextureName = FPaths::GetBaseFilename(TextureName);
    UTexture2D* MoonTexture = nullptr;
    if (!TextureName.IsEmpty())
    {
        // Dedicated moon surfaces take priority. Some moons share a planet texture.
        for (const TCHAR* Folder : { TEXT("MoonMaterials"), TEXT("PlanetMaterials") })
        {
            const FString Package = FString::Printf(TEXT("/Game/GameData/Galaxy/%s/%s"), Folder, *TextureName);
            if (!FPackageName::DoesPackageExist(Package)) continue;
            MoonTexture = LoadObject<UTexture2D>(nullptr, *(Package + TEXT(".") + TextureName));
            if (MoonTexture) break;
        }
    }
    // A generic planet BP may own a terrestrial material internally. Use the native
    // definition-driven sphere when this moon supplies an imported surface texture.
    const TSubclassOf<AActor> ResolvedMoonClass = MoonTexture
        ? TSubclassOf<AActor>(APlanetActor::StaticClass()) : ResolvePlanetActorClass(PlanetType, true);

    AActor* MoonActor = SpawnBodyActor(
        ResolvedMoonClass,
        MoonName,
        MoonWorldLocation,
        RadiusUnits,
        ParentActor,
        true,
        false);

    if (APlanetActor* MoonVisual = Cast<APlanetActor>(MoonActor))
    {
        MoonVisual->SetPlanetRadius(RadiusUnits);
        if (MoonTexture) MoonVisual->SetPlanetTextures(MoonTexture, nullptr, nullptr);
        const FVector RawLightDir = (StarAnchorWorldLocation - MoonWorldLocation).GetSafeNormal();
        MoonVisual->SetLightDirection(FVector(-RawLightDir.Z, RawLightDir.Y, RawLightDir.X));
    }

    RegisterSpawnedBody(
        MoonName,
        MoonActor,
        ParentActor,
        true,
        false,
        MoonWorldLocation,
        RadiusUnits,
        OrbitRadiusUnits);

    TrackRuntimeBody(
        MoonName,
        MoonBody,
        MoonActor);

    if (bSpawnRegionActors)
    {
        BuildRuntimeRegionForBody(
            MoonName,
            MoonWorldLocation,
            MoonActor,
            RadiusUnits,
            true);
    }

    UE_LOG(LogTemp, Warning,
        TEXT("[SystemSceneBuilder] MOON '%s' Parent='%s' ParentWorld=%s RuntimeOffsetKm=%s SceneOffset=%s SceneLoc=%s RadiusMeters=%.2f RadiusUnits=%.2f OrbitUnits=%.2f Actor=%s"),
        *MoonName,
        ANSI_TO_TCHAR(ParentPlanetBody->GetName()),
        *ParentWorldLocation.ToString(),
        *RuntimeOffsetKm.ToString(),
        *SceneOffset.ToString(),
        *MoonWorldLocation.ToString(),
        MoonRadiusMeters,
        RadiusUnits,
        OrbitRadiusUnits,
        *GetNameSafe(MoonActor));
}

void ASystemSceneBuilder::TrackRuntimeBody(
    const FString& BodyName,
    OrbitalBody* Body,
    AActor* Actor)
{
    if (!BodyName.IsEmpty() && Body)
    {
        RuntimeBodyMap.Add(BodyName, Body);
    }

    if (!BodyName.IsEmpty() && Actor)
    {
        BodyActorMap.Add(BodyName, Actor);
    }

    if (bEnableDebugLogs)
    {
        UE_LOG(LogTemp, Display,
            TEXT("[SystemSceneBuilder] TrackRuntimeBody Name='%s' Body=%p Actor=%s RuntimeBodyMap=%d BodyActorMap=%d"),
            *BodyName,
            Body,
            *GetNameSafe(Actor),
            RuntimeBodyMap.Num(),
            BodyActorMap.Num());
    }
}

void ASystemSceneBuilder::EnsureMissionSystem(StarSystem* System)
{
    if(!System || (LastResolvedName.Equals(UTF8_TO_TCHAR(System->GetName()),ESearchCase::IgnoreCase) && !SpawnedBodies.IsEmpty()))return;
    EndMissionSpace();ClearSpawnedBodies();
    LastResolvedName=UTF8_TO_TCHAR(System->GetName());
    BuildFromRuntimeSystem(System);
}

void ASystemSceneBuilder::RefreshRuntimeBodyRotations()
{
    for (const auto& Pair : RuntimeBodyMap)
    {
        const OrbitalBody* Body = Pair.Value;
        const auto* Found = BodyActorMap.Find(Pair.Key);
        AActor* Actor = Found ? Found->Get() : nullptr;
        if (!Body || !IsValid(Actor) || !FMath::IsFinite(Body->Rotation()) || Body->Rotation() <= 0 ||
            (Body->GetType() != Orbital::PLANET && Body->GetType() != Orbital::MOON)) continue;
        // WorldScape's live collision and the graded runway share a fixed frame.
        // Do not turn the globe under its stations or animate its proxy separately.
        if (Actor->IsA<AWorldScapeRoot>()) continue;
        const double Phase = -2.0 * PI * FMath::Fmod(StarSystem::GetStardate(), Body->Rotation()) / Body->Rotation();
        if (!FMath::IsFinite(Phase)) continue;
        if (auto* Planet = Cast<APlanetActor>(Actor)) Planet->SetAxialRotationPhaseRadians(Phase);
        else if (Actor->IsA<AGasGiantActor>())
        {
            TArray<UStaticMeshComponent*> Meshes;Actor->GetComponents(Meshes);
            for (auto* Mesh : Meshes)
            {
                if (!Mesh || Mesh->GetFName() != TEXT("CoreMesh")) continue;
                const TWeakObjectPtr<UStaticMeshComponent> Key(Mesh);
                if (!GasCoreBaseRotations.Contains(Key)) GasCoreBaseRotations.Add(Key,Mesh->GetRelativeRotation().Quaternion());
                Mesh->SetRelativeRotation(GasCoreBaseRotations.FindChecked(Key) * FQuat(FVector::UpVector,Phase));
            }
        }
    }
}

void ASystemSceneBuilder::RefreshRuntimeBodyTransforms()
{
    if (bMissionSpace) return;
    if (RuntimeBodyMap.Num() == 0 || BodyActorMap.Num() == 0)
    {
        return;
    }

    OrbitalBody* PrimaryStar = nullptr;

    for (const TPair<FString, OrbitalBody*>& Pair : RuntimeBodyMap)
    {
        if (Pair.Value && Pair.Value->GetType() == Orbital::STAR)
        {
            PrimaryStar = Pair.Value;
            break;
        }
    }

    if (!PrimaryStar)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] RefreshRuntimeBodyTransforms: no primary star found"));
        return;
    }

    const FVector StarRuntimeLoc = PrimaryStar->Location();
    const FVector StarSceneLoc = GetActorLocation();

    int32 MovedCount = 0;

    for (const TPair<FString, OrbitalBody*>& Pair : RuntimeBodyMap)
    {
        const FString& BodyName = Pair.Key;
        OrbitalBody* Body = Pair.Value;
        TObjectPtr<AActor>* FoundActor = BodyActorMap.Find(BodyName);

        if (!Body || !FoundActor || !(*FoundActor))
        {
            continue;
        }

        AActor* Actor = *FoundActor;
        FVector NewLocation = StarSceneLoc;

        if (Body != PrimaryStar)
        {
            const bool bIsMoon = (Body->GetType() == Orbital::MOON);
            const FVector RuntimeOffset = Body->Location() - StarRuntimeLoc;
            const FVector SceneOffset = ConvertRuntimeOffsetToSceneOffset(RuntimeOffset, bIsMoon);
            NewLocation = StarSceneLoc + SceneOffset;
        }

        const FVector OldLocation = Actor->GetActorLocation();
        const bool bMoved = !OldLocation.Equals(NewLocation, 0.01f);

        const FVector SmoothedLocation = FMath::VInterpTo(
            OldLocation,
            NewLocation,
            GetWorld()->GetDeltaSeconds(),
            3.0f);

        Actor->SetActorLocation(SmoothedLocation);

        for (FSpawnedSystemBody& Entry : SpawnedBodies)
        {
            if (Entry.Actor == Actor)
            {
                Entry.SpawnLocation = NewLocation;
                break;
            }
        }

        if (bMoved)
        {
            ++MovedCount;
        }

        if (bEnableDebugLogs && bLogEveryTick)
        {
            UE_LOG(LogTemp, Warning,
                TEXT("[SystemSceneBuilder] Refresh Body='%s' Type=%d RuntimeLoc=%s StarRuntimeLoc=%s OldLoc=%s NewLoc=%s Moved=%s"),
                *BodyName,
                (int32)Body->GetType(),
                *Body->Location().ToString(),
                *StarRuntimeLoc.ToString(),
                *OldLocation.ToString(),
                *NewLocation.ToString(),
                bMoved ? TEXT("true") : TEXT("false"));
        }
    }

    if (bEnableDebugLogs && !bLogEveryTick && DebugLogIntervalSeconds > 0.0f && DebugTickAccumulator >= DebugLogIntervalSeconds)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] RefreshRuntimeBodyTransforms complete. MovedCount=%d"),
            MovedCount);
    }
}

namespace
{
constexpr TCHAR JanekPlanetClassPath[] = TEXT("/Game/Models/Universe/BP_Janek.BP_Janek_C");
const FName JanekWorldScapeTag(TEXT("JanekWorldScape"));
constexpr TCHAR JanekCloudMaterial[] = TEXT("/WorldScape/Ressources/Materials/WorldScapeMaterials/Cloud/MI_Cloud_WorldScape.MI_Cloud_WorldScape");

void ScaleJanekOceanWaves(AWorldScapeRoot& Globe)
{
    constexpr double DemoPlanetRadius = 637817792.0;
    const UMaterialInterface* Ocean = Globe.OceanMaterial.DefaultMaterial;
    if (!Ocean || Globe.MaterialOceanInstances.IsEmpty()) return;

    // Both the active pilot and presentation camera request the same waves.
    // Reapply only when WorldScape replaces a ring material or the radius changes.
    struct FWaveState
    {
        TWeakObjectPtr<AWorldScapeRoot> Root;
        TWeakObjectPtr<const UMaterialInterface> Material;
        TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> Rings;
        double Scale = 0.;
    };
    static FWaveState Last;
    const double Scale = Globe.PlanetScale / DemoPlanetRadius;
    bool bSame = Last.Root.Get()==&Globe && Last.Scale==Scale && Last.Material.Get()==Ocean &&
        Last.Rings.Num()==Globe.MaterialOceanInstances.Num();
    for (int32 I=0; bSame && I<Last.Rings.Num(); ++I)
        bSame = Last.Rings[I].Get() == Globe.MaterialOceanInstances[I];
    if (bSame) return;
    Last.Root = &Globe;
    Last.Scale = Scale;
    Last.Material = Ocean;
    Last.Rings.Reset();
    for (UMaterialInstanceDynamic* Ring : Globe.MaterialOceanInstances) Last.Rings.Add(Ring);
    for (const FName Parameter : {FName(TEXT("B")), FName(TEXT("B_2")), FName(TEXT("BWaveheight2"))})
    {
        float DemoAmplitude = 0.0f;
        if (!Ocean->GetScalarParameterValue(FMaterialParameterInfo(Parameter), DemoAmplitude))
            continue;

        for (UMaterialInstanceDynamic* Material : Globe.MaterialOceanInstances)
            if (IsValid(Material))
                Material->SetScalarParameterValue(Parameter, static_cast<float>(DemoAmplitude * Scale));
    }
}

void UpdateJanekOrbitRendering(AWorldScapeRoot& Globe, bool bOrbit)
{
    if (Globe.bCacheOrbitalMesh != bOrbit)
    {
        Globe.OrbitalMeshAnchor = FVector::ZeroVector;
        Globe.bCacheOrbitalMesh = bOrbit;
        if (bOrbit) PlanetSettlements::SetSurfaceCollision(Globe,false);
    }
    const auto* Defaults = Globe.GetClass()->GetDefaultObject<AWorldScapeRoot>();
    static TAutoConsoleVariable<int32> FullWorldScape(TEXT("ssw.Janek.FullWorldScape"),1,
        TEXT("Use Janek's full WorldScape demo terrain material in orbit as well as on the ground."));
    if(FullWorldScape.GetValueOnGameThread()!=0)
    {
        // Keep one material and coastline through the continuous descent. No baked orbital texture.
        if(Globe.TerrainMaterial!=Defaults->TerrainMaterial)Globe.TerrainMaterial=Defaults->TerrainMaterial;
        Globe.bOcean=Defaults->bOcean;
        return;
    }
    if (bOrbit)
    {
        // The baked WorldScape colors include both land and sea. Use them on
        // the live terrain so the separate water mesh cannot occlude the coast.
        constexpr TCHAR SurfacePath[] = TEXT("/Game/Models/Universe/Planets/Janek/M_JanekWorldScapeOrbitalSurface.M_JanekWorldScapeOrbitalSurface");
        const TSoftObjectPtr<UMaterialInterface> Surface{FSoftObjectPath(SurfacePath)};
        auto* Material = Surface.LoadSynchronous();
        if (!Material) return;

        if (Globe.TerrainMaterial.DefaultMaterial != Material)
        {
            Globe.TerrainMaterial.MaterialsLod.Reset();
            Globe.TerrainMaterial.DefaultMaterial = Material;
        }
        Globe.bOcean = false;
    }
    else
    {
        if (Globe.TerrainMaterial != Defaults->TerrainMaterial)
            Globe.TerrainMaterial = Defaults->TerrainMaterial;
        Globe.bOcean = Defaults->bOcean;
    }
}

void SetJanekPresentationRadius(AActor& Planet, double Radius, bool bMissionSpace)
{
    // WorldScape authors dimensions in centimetres. SSW mission space uses
    // one Unreal unit per metre and the system view uses a compressed scale.
    const AActor* Defaults = Planet.GetClass()->GetDefaultObject<AActor>();
    const auto* PlanetScale = FindFProperty<FFloatProperty>(Planet.GetClass(), TEXT("PlanetScale"));
    if (!Defaults || !PlanetScale) return;
    const double AuthoredRadius = PlanetScale->GetPropertyValue_InContainer(Defaults);
    if (AuthoredRadius <= 0.0) return;
    PlanetScale->SetPropertyValue_InContainer(&Planet, Radius);
    for (const FName PropertyName : {FName(TEXT("NoiseIntensity")),
        FName(TEXT("TriangleSize")), FName(TEXT("OceanTriangleSize")),
        FName(TEXT("PlanetaryMapHeight")), FName(TEXT("PlanetaryAltitude")),
        FName(TEXT("PlanetaryMinOceanHeight")), FName(TEXT("PlanetaryMaxOceanHeight"))})
    {
        if (const auto* Property = FindFProperty<FFloatProperty>(Planet.GetClass(), PropertyName))
            Property->SetPropertyValue_InContainer(&Planet,
                Property->GetPropertyValue_InContainer(Defaults) * Radius / AuthoredRadius);
    }
    if (auto* Globe = Cast<AWorldScapeRoot>(&Planet))
    {
        // The stock Earth-like demo uses a zero sea datum. The runway lake
        // has its own water elevation through the local height-map volume.
        Globe->OceanHeight = 0.0f;
        Globe->Ocean_UpdatePlanetLocation = true;
        Globe->Terrain_UpdatePlanetLocation = true;
        Globe->bGenerateWorldScape = true;
        ScaleJanekOceanWaves(*Globe);
    }

    // Convert scene distances to the renderer units at the component boundary.
    constexpr double WorldUnitsPerRenderKm = 100000.0;
    constexpr double MissionUnitsPerMetre = 1.0;
    const auto ToRenderKm = [](double WorldUnits)
    {
        return static_cast<float>(WorldUnits / WorldUnitsPerRenderKm);
    };
    const float RenderRadiusKm = ToRenderKm(Radius);
    const double ProfileScale = bMissionSpace ? Radius / (5400000.0 * MissionUnitsPerMetre) : 0.0;
    const auto MissionAltitudeToRenderKm = [&](double Metres)
    {
        return ToRenderKm(Metres * ProfileScale * MissionUnitsPerMetre);
    };
    if (auto* Atmosphere = Planet.FindComponentByClass<USkyAtmosphereComponent>())
    {
        Atmosphere->SetBottomRadius(RenderRadiusKm);
        Atmosphere->SetAtmosphereHeight(bMissionSpace ? MissionAltitudeToRenderKm(20000.0) : RenderRadiusKm * 0.025f);
    }
    if (auto* Clouds = Planet.FindComponentByClass<UVolumetricCloudComponent>())
    {
        Clouds->SetPlanetRadius(RenderRadiusKm);
        Clouds->SetLayerBottomAltitude(bMissionSpace ? MissionAltitudeToRenderKm(4000.0) : RenderRadiusKm * (4.0f / 5400.0f));
        Clouds->SetLayerHeight(bMissionSpace ? MissionAltitudeToRenderKm(10000.0) : RenderRadiusKm * (10.0f / 5400.0f));
        // Mission distances use one Unreal unit per metre. Include the globe's
        // orbital presentation range when setting the renderer's cloud cutoff.
        Clouds->SetTracingStartMaxDistance(1000.0f);
    }
}

}

AActor* ASystemSceneBuilder::SpawnBodyActor(
    TSubclassOf<AActor> BodyClass,
    const FString& BodyName,
    const FVector& WorldLocation,
    float VisualRadiusUnits,
    AActor* ParentActor,
    bool bIsMoon,
    bool bIsStar)
{
    if (!BodyClass)
    {
        UE_LOG(LogTemp, Error,
            TEXT("[SystemSceneBuilder] SpawnBodyActor: BodyClass is null for '%s'"),
            *BodyName);
        return nullptr;
    }

    UWorld* World = GetWorld();
    if (!World)
    {
        UE_LOG(LogTemp, Error,
            TEXT("[SystemSceneBuilder] SpawnBodyActor: World is null for '%s'"),
            *BodyName);
        return nullptr;
    }

    FActorSpawnParameters Params;
    Params.Owner = this;
    Params.SpawnCollisionHandlingOverride =
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    const bool bJanekWorldScape = BodyClass->GetPathName() == JanekPlanetClassPath;
    Params.bDeferConstruction = bJanekWorldScape;
    AActor* Spawned = World->SpawnActor<AActor>(
        BodyClass,
        WorldLocation,
        FRotator::ZeroRotator,
        Params);

    if (!Spawned)
    {
        UE_LOG(LogTemp, Error,
            TEXT("[SystemSceneBuilder] SpawnBodyActor: FAILED to spawn '%s'"),
            *BodyName);
        return nullptr;
    }

#if WITH_EDITOR
    // Presentation-only Outliner labels. Preserve BodyName in all legacy
    // registries/maps so CAMERA targets such as "Solus" still resolve.
    const FString DisplayName = bIsStar
        ? FString::Printf(TEXT("%s_Star"),
            *(TargetSystemName.IsEmpty() ? BodyName : TargetSystemName))
        : FString::Printf(TEXT("%s_%s"),
            *BodyName, bIsMoon ? TEXT("Moon") : TEXT("Planet"));
    Spawned->SetActorLabel(DisplayName);
#endif

    if (ParentActor && !bJanekWorldScape)
    {
        Spawned->AttachToActor(
            ParentActor,
            FAttachmentTransformRules::KeepWorldTransform);
    }

    const float SafeRadius = FMath::Max(VisualRadiusUnits, 1.0f);

    if (bJanekWorldScape)
    {
        Spawned->Tags.AddUnique(JanekWorldScapeTag);
        if (auto* Globe = Cast<AWorldScapeRoot>(Spawned))
            Globe->SurfaceClimateTable = HyperPlanetClimate::BuildSurfaceTable(LastResolvedName,BodyName);
        SetJanekPresentationRadius(*Spawned, SafeRadius, bMissionSpace);
        if (auto* Globe=Cast<AWorldScapeRoot>(Spawned))
            if (const auto* Env=UStarshatterEnvironmentSubsystem::Get())
                if (const auto* Planet=Env->PlanetMapByName.Find(TEXT("Janek")))
                    PlanetSettlements::Reserve(*Globe,Planet->Locations,5400000.);
        Spawned->FinishSpawning(FTransform(FRotator::ZeroRotator, WorldLocation));
        if (ParentActor) Spawned->AttachToActor(ParentActor, FAttachmentTransformRules::KeepWorldTransform);
        if (auto* Material = LoadObject<UMaterialInterface>(nullptr, JanekCloudMaterial);
            Material && Material->GetMaterial()->MaterialDomain == MD_Volume)
        {
            auto* Atmosphere = NewObject<USkyAtmosphereComponent>(Spawned);
            Atmosphere->SetupAttachment(Spawned->GetRootComponent());
            Atmosphere->TransformMode = ESkyAtmosphereTransformMode::PlanetCenterAtComponentTransform;
            Atmosphere->SetRayleighScatteringScale(0.15f);
            Spawned->AddInstanceComponent(Atmosphere);
            Atmosphere->RegisterComponent();

            auto* Clouds = NewObject<UVolumetricCloudComponent>(Spawned);
            Clouds->SetupAttachment(Spawned->GetRootComponent());
            Clouds->SetMaterial(Material);
            Spawned->AddInstanceComponent(Clouds);
            Clouds->RegisterComponent();
        }
        else
        {
            UE_LOG(LogTemp, Error, TEXT("WorldScape Janek cloud material unavailable. Enable the Volumetrics plugin."));
        }
        SetJanekPresentationRadius(*Spawned, SafeRadius, bMissionSpace);
        // A direct mission entry spawns the system map and selects the physical
        // radius in the same frame. Skip that transient map mesh. Surface setup
        // unfreezes the globe after grading, otherwise resume on the next frame.
        if (auto* Globe = Cast<AWorldScapeRoot>(Spawned);
            Globe && !bMissionSpace && GetWorld()->IsGameWorld() && !Globe->bFreezeGeneration)
        {
            Globe->bFreezeGeneration = true;
            FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(Globe,
                [Globe, SpawnFrame = GFrameCounter](float)
                {
                    if (GFrameCounter == SpawnFrame) return true;
                    Globe->bFreezeGeneration = false;
                    return false;
                }));
        }
    }
    else if (AGasGiantActor* GasGiant = Cast<AGasGiantActor>(Spawned))
    {
        GasGiant->SetPlanetRadius(SafeRadius);

        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] GasGiantActor '%s' RadiusUnits=%.2f"),
            *BodyName,
            SafeRadius);
    }
    else if (APlanetActor* Planet = Cast<APlanetActor>(Spawned))
    {
        Planet->SetPlanetRadius(SafeRadius);

        UE_LOG(LogTemp, Display,
            TEXT("[SystemSceneBuilder] PlanetActor '%s' RadiusUnits=%.2f"),
            *BodyName,
            SafeRadius);
    }
    else
    {
        // Stars already passed through the star-specific scale limits.
        const float FinalScale = bIsStar ? VisualRadiusUnits : FMath::Clamp(
            VisualRadiusUnits, ScaleSettings.MinBodyScaleUnits, ScaleSettings.MaxBodyScaleUnits);

        Spawned->SetActorScale3D(FVector(FinalScale));

        UE_LOG(LogTemp, Display,
            TEXT("[SystemSceneBuilder] GenericActor '%s' Scale=%.2f"),
            *BodyName,
            FinalScale);
    }

    if (AStaticMeshActor* SMA = Cast<AStaticMeshActor>(Spawned))
    {
        if (UStaticMeshComponent* SMC = SMA->GetStaticMeshComponent())
        {
            SMC->SetMobility(EComponentMobility::Movable);

            if (Spawned->GetClass() == AStaticMeshActor::StaticClass())
            {
                static UStaticMesh* SphereMesh = nullptr;

                if (!SphereMesh)
                {
                    SphereMesh = LoadObject<UStaticMesh>(
                        nullptr,
                        TEXT("/Engine/BasicShapes/Sphere.Sphere"));
                }

                if (SphereMesh)
                {
                    SMC->SetStaticMesh(SphereMesh);
                }
            }
        }
    }

    SpawnedActors.Add(Spawned);
    BodyActorMap.Add(BodyName, Spawned);

    UE_LOG(LogTemp, Display,
        TEXT("[SystemSceneBuilder] SpawnBodyActor SUCCESS '%s' Actor=%s Class=%s Loc=%s RadiusUnits=%.2f Parent=%s"),
        *BodyName,
        *GetNameSafe(Spawned),
        *GetNameSafe(Spawned->GetClass()),
        *WorldLocation.ToString(),
        VisualRadiusUnits,
        *GetNameSafe(ParentActor));

    return Spawned;
}

AActor* ASystemSceneBuilder::SpawnOrbitActor(
    const FString& OrbitName,
    const FVector& WorldLocation,
    float OrbitRadiusUnits,
    AActor* ParentActor)
{
    if (!OrbitActorClass)
    {
        UE_LOG(LogTemp, Error,
            TEXT("[SystemSceneBuilder] SpawnOrbitActor: OrbitActorClass is null for '%s'"),
            *OrbitName);
        return nullptr;
    }

    if (!GetWorld())
    {
        UE_LOG(LogTemp, Error,
            TEXT("[SystemSceneBuilder] SpawnOrbitActor: World is null for '%s'"),
            *OrbitName);
        return nullptr;
    }

    FActorSpawnParameters SpawnParams;
    SpawnParams.Owner = this;
    SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    const FString FullName = OrbitName + TEXT("_ORBIT");
    SpawnParams.Name = FName(*FullName);

    AActor* Spawned = GetWorld()->SpawnActor<AActor>(
        OrbitActorClass,
        WorldLocation,
        FRotator::ZeroRotator,
        SpawnParams);

    if (!Spawned)
    {
        UE_LOG(LogTemp, Error,
            TEXT("[SystemSceneBuilder] SpawnOrbitActor: failed to spawn '%s'"),
            *OrbitName);
        return nullptr;
    }

#if WITH_EDITOR
    Spawned->SetActorLabel(FullName);
#endif

    USceneComponent* Root = Spawned->GetRootComponent();
    if (Root)
    {
        Root->SetMobility(EComponentMobility::Movable);
    }

    AStaticMeshActor* SMA = Cast<AStaticMeshActor>(Spawned);
    if (SMA && SMA->GetStaticMeshComponent())
    {
        SMA->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);

        static UStaticMesh* SphereMesh = nullptr;
        if (!SphereMesh)
        {
            SphereMesh = LoadObject<UStaticMesh>(
                nullptr,
                TEXT("/Engine/BasicShapes/Sphere.Sphere"));
        }

        if (SphereMesh)
        {
            SMA->GetStaticMeshComponent()->SetStaticMesh(SphereMesh);
        }
    }

    Spawned->SetActorScale3D(FVector(OrbitRadiusUnits));

    if (ParentActor)
    {
        Spawned->AttachToActor(
            ParentActor,
            FAttachmentTransformRules::KeepWorldTransform);
    }
    else
    {
        Spawned->AttachToActor(
            this,
            FAttachmentTransformRules::KeepWorldTransform);
    }

    SpawnedActors.Add(Spawned);

    RegisterSpawnedBody(
        FullName,
        Spawned,
        ParentActor,
        false,
        true,
        WorldLocation,
        0.0f,
        OrbitRadiusUnits);

    if (bEnableDebugLogs)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] Spawned orbit '%s' Actor=%s Loc=%s Radius=%.2f"),
            *FullName,
            *GetNameSafe(Spawned),
            *WorldLocation.ToString(),
            OrbitRadiusUnits);
    }

    return Spawned;
}

float ASystemSceneBuilder::ConvertRadiusKmToSceneUnits(float RadiusKm) const
{
    return USystemUtils::RadiusKmToSceneUnitsClamped(
        RadiusKm,
        ScaleSettings.RadiusUnitsPerThousandKm,
        ScaleSettings.MinBodyScaleUnits,
        ScaleSettings.MaxBodyScaleUnits);
}

FVector ASystemSceneBuilder::ConvertRuntimeOffsetToSceneOffset(
    const FVector& RuntimeOffsetKm,
    bool bIsMoon) const
{
    const float RuntimeDistanceKm = RuntimeOffsetKm.Size();
    const float SceneDistance = ConvertOrbitKmToSceneUnits(RuntimeDistanceKm, bIsMoon);

    FVector Direction = RuntimeOffsetKm.GetSafeNormal();
    if (Direction.IsNearlyZero())
    {
        Direction = FVector::ForwardVector;
    }

    const FVector SceneOffset(
        Direction.X * SceneDistance,
        ScaleSettings.VerticalOffset,
        Direction.Y * SceneDistance);

    if (bEnableDebugLogs && bLogEveryTick)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] ConvertRuntimeOffsetToSceneOffset RuntimeOffset=%s DistanceKm=%.2f SceneDistance=%.2f Dir=%s SceneOffset=%s bIsMoon=%s"),
            *RuntimeOffsetKm.ToString(),
            RuntimeDistanceKm,
            SceneDistance,
            *Direction.ToString(),
            *SceneOffset.ToString(),
            bIsMoon ? TEXT("true") : TEXT("false"));
    }

    return SceneOffset;
}

FVector ASystemSceneBuilder::ConvertLegacyCameraOffsetToSceneOffset(const FVector& LegacyOffset) const
{
    if (ScaleSettings.ScaleMode == ESystemSceneScaleMode::LegacyCinematic)
    {
        return FVector(
            LegacyOffset.X,
            LegacyOffset.Z,
            LegacyOffset.Y);
    }

    const float LegacyDistance = LegacyOffset.Size();

    if (LegacyDistance <= KINDA_SMALL_NUMBER)
    {
        return FVector(-2500.0f, -500.0f, 1500.0f);
    }

    const float SceneDistance = ConvertOrbitKmToSceneUnits(LegacyDistance, false);

    FVector Dir = LegacyOffset.GetSafeNormal();
    if (Dir.IsNearlyZero())
    {
        Dir = FVector(0.0f, 0.0f, 1.0f);
    }

    const FVector SceneOffset(
        Dir.X * SceneDistance,
        Dir.Z * SceneDistance,
        Dir.Y * SceneDistance);

    UE_LOG(LogTemp, Warning,
        TEXT("[SystemSceneBuilder] ConvertLegacyCameraOffsetToSceneOffset LegacyOffset=%s LegacyDistance=%.2f SceneDistance=%.2f Dir=%s SceneOffset=%s"),
        *LegacyOffset.ToString(),
        LegacyDistance,
        SceneDistance,
        *Dir.ToString(),
        *SceneOffset.ToString());

    return SceneOffset;
}

UStarshatterEnvironmentSubsystem* ASystemSceneBuilder::GetEnvironmentSubsystem() const
{
    UWorld* World = GetWorld();
    if (!World)
    {
        return nullptr;
    }

    UGameInstance* GI = World->GetGameInstance();
    if (!GI)
    {
        return nullptr;
    }

    return GI->GetSubsystem<UStarshatterEnvironmentSubsystem>();
}

void ASystemSceneBuilder::FocusPlayerCameraOnSystem(const FVector& FocusPoint, float Distance) const
{
    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }

    APlayerController* PC = World->GetFirstPlayerController();
    if (!PC)
    {
        return;
    }

    const FVector CameraLocation = FocusPoint + FVector(-Distance, 0.0f, Distance * 0.35f);
    const FRotator CameraRotation = (FocusPoint - CameraLocation).Rotation();

    if (PC->PlayerCameraManager)
    {
        PC->SetInitialLocationAndRotation(CameraLocation, CameraRotation);
        PC->SetControlRotation(CameraRotation);
    }

    if (bEnableDebugLogs)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] Camera moved to %s looking at %s"),
            *CameraLocation.ToString(),
            *FocusPoint.ToString());
    }
}

void ASystemSceneBuilder::FocusPlayerCameraOnSpawnedBodies() const
{
    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }

    APlayerController* PC = World->GetFirstPlayerController();
    if (!PC)
    {
        return;
    }

    bool bHasAnyBodies = false;
    FVector MinBounds(FLT_MAX, FLT_MAX, FLT_MAX);
    FVector MaxBounds(-FLT_MAX, -FLT_MAX, -FLT_MAX);
    float MaxStarRadius = 0.0f;

    for (const FSpawnedSystemBody& Entry : SpawnedBodies)
    {
        if (Entry.bIsOrbit || !Entry.Actor)
        {
            continue;
        }

        bHasAnyBodies = true;

        const FVector P = Entry.SpawnLocation;

        MinBounds.X = FMath::Min(MinBounds.X, P.X);
        MinBounds.Y = FMath::Min(MinBounds.Y, P.Y);
        MinBounds.Z = FMath::Min(MinBounds.Z, P.Z);

        MaxBounds.X = FMath::Max(MaxBounds.X, P.X);
        MaxBounds.Y = FMath::Max(MaxBounds.Y, P.Y);
        MaxBounds.Z = FMath::Max(MaxBounds.Z, P.Z);

        if (!Entry.bIsMoon && !Entry.ParentActor)
        {
            MaxStarRadius = FMath::Max(MaxStarRadius, Entry.VisualRadiusUnits);
        }
    }

    if (!bHasAnyBodies)
    {
        return;
    }

    const FVector FocusPoint = (MinBounds + MaxBounds) * 0.5f;

    const float SpanX = MaxBounds.X - MinBounds.X;
    const float SpanY = MaxBounds.Y - MinBounds.Y;
    const float SpanZ = MaxBounds.Z - MinBounds.Z;
    const float MaxSpan = FMath::Max3(SpanX, SpanY, SpanZ);

    const float Distance = FMath::Max(MaxSpan * 2.0f, MaxStarRadius * 6.0f);
    const FVector CameraLocation = FocusPoint + FVector(-Distance, -Distance * 0.25f, Distance * 0.85f);
    const FRotator CameraRotation = (FocusPoint - CameraLocation).Rotation();

    PC->SetInitialLocationAndRotation(CameraLocation, CameraRotation);
    PC->SetControlRotation(CameraRotation);

    if (PC->PlayerCameraManager)
    {
        PC->PlayerCameraManager->SetGameCameraCutThisFrame();
    }

    if (bEnableDebugLogs)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] Camera Focus=%s Camera=%s SpanX=%.2f SpanY=%.2f SpanZ=%.2f MaxStarRadius=%.2f"),
            *FocusPoint.ToString(),
            *CameraLocation.ToString(),
            SpanX,
            SpanY,
            SpanZ,
            MaxStarRadius);
    }
}

float ASystemSceneBuilder::ConvertStarRadiusKmToSceneUnits(float RadiusKm) const
{
    const float Raw = USystemUtils::RadiusKmToSceneUnitsClamped(
        RadiusKm,
        ScaleSettings.RadiusUnitsPerThousandKm,
        ScaleSettings.MinBodyScaleUnits,
        ScaleSettings.MaxBodyScaleUnits);

    return FMath::Clamp(
        Raw,
        ScaleSettings.MinStarScaleUnits,
        ScaleSettings.MaxStarScaleUnits);
}

float ASystemSceneBuilder::ConvertPlanetRadiusToSceneUnits(float RadiusMeters) const
{
    const float RadiusKm = RadiusMeters / 1000.0f;

    const float Units =
        (RadiusKm / 1000.0f) *
        ScaleSettings.RadiusUnitsPerThousandKm;

    return FMath::Clamp(
        Units,
        ScaleSettings.MinPlanetScaleUnits,
        ScaleSettings.MaxPlanetScaleUnits);
}

void ASystemSceneBuilder::LogRuntimeSystemSummary(StarSystem* RuntimeSystem) const
{
    if (!RuntimeSystem)
    {
        return;
    }

    UE_LOG(LogTemp, Warning,
        TEXT("[SystemSceneBuilder] RuntimeSystem Summary Name='%s' Location=%s Radius=%.2f"),
        ANSI_TO_TCHAR(RuntimeSystem->GetName()),
        *RuntimeSystem->GetLocation().ToString(),
        RuntimeSystem->GetRadius());

    List<OrbitalBody>& Bodies = RuntimeSystem->GetBodies();
    ListIter<OrbitalBody> StarIter = Bodies;

    while (++StarIter)
    {
        OrbitalBody* StarBody = StarIter.value();
        if (!StarBody)
        {
            continue;
        }

        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder]   STAR Name='%s' Loc=%s Radius=%.2f Orbit=%.2f"),
            ANSI_TO_TCHAR(StarBody->GetName()),
            *StarBody->Location().ToString(),
            StarBody->Radius(),
            StarBody->Orbit());

        ListIter<OrbitalBody> PlanetIter = StarBody->Satellites();
        while (++PlanetIter)
        {
            OrbitalBody* PlanetBody = PlanetIter.value();
            if (!PlanetBody)
            {
                continue;
            }

            UE_LOG(LogTemp, Warning,
                TEXT("[SystemSceneBuilder]     PLANET Name='%s' Loc=%s Radius=%.2f Orbit=%.2f"),
                ANSI_TO_TCHAR(PlanetBody->GetName()),
                *PlanetBody->Location().ToString(),
                PlanetBody->Radius(),
                PlanetBody->Orbit());

            ListIter<OrbitalBody> MoonIter = PlanetBody->Satellites();
            while (++MoonIter)
            {
                OrbitalBody* MoonBody = MoonIter.value();
                if (!MoonBody)
                {
                    continue;
                }

                UE_LOG(LogTemp, Warning,
                    TEXT("[SystemSceneBuilder]       MOON Name='%s' Loc=%s Radius=%.2f Orbit=%.2f"),
                    ANSI_TO_TCHAR(MoonBody->GetName()),
                    *MoonBody->Location().ToString(),
                    MoonBody->Radius(),
                    MoonBody->Orbit());
            }
        }
    }
}

void ASystemSceneBuilder::LogTrackedBodies(const TCHAR* Label) const
{
    UE_LOG(LogTemp, Display,
        TEXT("[SystemSceneBuilder] %s RuntimeBodyMap=%d BodyActorMap=%d"),
        Label ? Label : TEXT("TrackedBodies"),
        RuntimeBodyMap.Num(),
        BodyActorMap.Num());

    for (const TPair<FString, OrbitalBody*>& Pair : RuntimeBodyMap)
    {
        const FString& Name = Pair.Key;
        OrbitalBody* Body = Pair.Value;
        const TObjectPtr<AActor>* FoundActor = BodyActorMap.Find(Name);

        UE_LOG(LogTemp, Display,
            TEXT("[SystemSceneBuilder]   %s Body=%p Type=%d RuntimeLoc=%s Actor=%s ActorLoc=%s"),
            *Name,
            Body,
            Body ? (int32)Body->GetType() : -1,
            Body ? *Body->Location().ToString() : TEXT("<null>"),
            FoundActor && *FoundActor ? *GetNameSafe(*FoundActor) : TEXT("<null>"),
            FoundActor && *FoundActor ? *(*FoundActor)->GetActorLocation().ToString() : TEXT("<null>"));
    }
}

bool ASystemSceneBuilder::FindSpawnedBodyByName(
    const FString& BodyName,
    FSpawnedSystemBody& OutBody) const
{
    const FString SearchName = BodyName.TrimStartAndEnd();

    if (SearchName.IsEmpty())
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] FindSpawnedBodyByName: empty search name"));
        return false;
    }

    UE_LOG(LogTemp, Warning,
        TEXT("[FindBody] Searching='%s' SpawnedBodies=%d"),
        *SearchName,
        SpawnedBodies.Num());

    const FSpawnedSystemBody* ExactBodyMatch = nullptr;
    const FSpawnedSystemBody* PartialBodyMatch = nullptr;

    for (const FSpawnedSystemBody& Entry : SpawnedBodies)
    {
        const FString EntryName = Entry.BodyName.TrimStartAndEnd();

        UE_LOG(LogTemp, Warning,
            TEXT("[FindBody] Candidate BodyName='%s' Actor=%s IsOrbit=%d IsMoon=%d Parent=%s Radius=%.2f"),
            *EntryName,
            *GetNameSafe(Entry.Actor),
            Entry.bIsOrbit ? 1 : 0,
            Entry.bIsMoon ? 1 : 0,
            *GetNameSafe(Entry.ParentActor),
            Entry.VisualRadiusUnits);

        if (Entry.bIsOrbit)
        {
            continue;
        }

        if (EntryName.Equals(SearchName, ESearchCase::IgnoreCase))
        {
            ExactBodyMatch = &Entry;
            break;
        }

        if (!PartialBodyMatch &&
            EntryName.Contains(SearchName, ESearchCase::IgnoreCase))
        {
            PartialBodyMatch = &Entry;
        }
    }

    const FSpawnedSystemBody* BestMatch =
        ExactBodyMatch ? ExactBodyMatch : PartialBodyMatch;

    if (!BestMatch)
    {
        UE_LOG(LogTemp, Error,
            TEXT("[FindBody] FAILED Search='%s'. No body match."),
            *SearchName);
        return false;
    }

    OutBody = *BestMatch;

    UE_LOG(LogTemp, Warning,
        TEXT("[FindBody] FOUND Search='%s' -> BodyName='%s' Actor=%s Loc=%s Radius=%.2f"),
        *SearchName,
        *OutBody.BodyName,
        *GetNameSafe(OutBody.Actor),
        OutBody.Actor ? *OutBody.Actor->GetActorLocation().ToString() : TEXT("NULL"),
        OutBody.VisualRadiusUnits);

    return true;
}

bool ASystemSceneBuilder::GetBodyWorldLocationByName(
    const FString& BodyName,
    FVector& OutWorldLocation) const
{
    OutWorldLocation = FVector::ZeroVector;

    FSpawnedSystemBody FoundBody;
    if (!FindSpawnedBodyByName(BodyName, FoundBody))
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] GetBodyWorldLocationByName: body not found '%s'"),
            *BodyName);
        return false;
    }

    if (!FoundBody.Actor)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] GetBodyWorldLocationByName: found '%s' but actor is null"),
            *BodyName);
        return false;
    }

    OutWorldLocation = FoundBody.Actor->GetActorLocation();

    UE_LOG(LogTemp, Warning,
        TEXT("[SystemSceneBuilder] GetBodyWorldLocationByName: '%s' -> %s"),
        *BodyName,
        *OutWorldLocation.ToString());

    return true;
}

bool ASystemSceneBuilder::FocusCameraOnBodyByName(
    const FString& BodyName,
    const FVector& CameraOffset,
    float BlendSeconds)
{
    UWorld* World = GetWorld();
    if (!World)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] FocusCameraOnBodyByName: World is null"));
        return false;
    }

    APlayerController* PC = World->GetFirstPlayerController();
    if (!PC)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] FocusCameraOnBodyByName: PlayerController is null"));
        return false;
    }

    UE_LOG(LogTemp, Error,
        TEXT("[SystemSceneBuilder] FocusCameraOnBodyByName: Body='%s' CameraOffset=%s Blend=%.2f"),
        *BodyName,
        *CameraOffset.ToString(),
        BlendSeconds);

    FSpawnedSystemBody FoundBody;
    if (!FindSpawnedBodyByName(BodyName, FoundBody))
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] FocusCameraOnBodyByName: body not found '%s'"),
            *BodyName);
        return false;
    }

    UE_LOG(LogTemp, Error,
        TEXT("[SystemSceneBuilder] FocusCameraOnBodyByName: Target='%s' Found='%s' Actor=%s Parent=%s IsOrbit=%d IsMoon=%d Radius=%.2f Loc=%s"),
        *BodyName,
        *FoundBody.BodyName,
        *GetNameSafe(FoundBody.Actor),
        *GetNameSafe(FoundBody.ParentActor),
        FoundBody.bIsOrbit ? 1 : 0,
        FoundBody.bIsMoon ? 1 : 0,
        FoundBody.VisualRadiusUnits,
        FoundBody.Actor ? *FoundBody.Actor->GetActorLocation().ToString() : TEXT("NULL"));

    if (!FoundBody.Actor)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] FocusCameraOnBodyByName: found '%s' but Actor is null"),
            *BodyName);
        return false;
    }

    const FVector FocusPoint = FoundBody.Actor->GetActorLocation();

    const bool bIsPlanetOrMoon =
        !FoundBody.bIsOrbit &&
        (FoundBody.bIsMoon || FoundBody.ParentActor != nullptr);

    FVector FinalOffset = FVector::ZeroVector;

    if (bIsPlanetOrMoon)
    {
        const float VisualRadius =
            FMath::Max(FoundBody.VisualRadiusUnits, 100.0f);

        const float CameraDistance = FMath::Clamp(
            VisualRadius * 6.0f,
            2000.0f,
            30000.0f);

        if (!CameraOffset.IsNearlyZero())
        {
            UE_LOG(LogTemp, Warning,
                TEXT("[SystemSceneBuilder] FocusCameraOnBodyByName Ignoring legacy CameraOffset for planet '%s': %s"),
                *BodyName,
                *CameraOffset.ToString());
        }

        const FVector Dir =
            FVector(-1.0f, -0.25f, 0.45f).GetSafeNormal();

        FinalOffset = Dir * CameraDistance;

        UE_LOG(LogTemp, Warning,
            TEXT("[PlanetCameraDistance FIXED] Target='%s' VisualRadius=%.2f CameraDistance=%.2f Dir=%s FinalOffset=%s"),
            *BodyName,
            VisualRadius,
            CameraDistance,
            *Dir.ToString(),
            *FinalOffset.ToString());
    }
    else
    {
        FinalOffset = ConvertLegacyCameraOffsetToSceneOffset(CameraOffset);

        if (FinalOffset.IsNearlyZero())
        {
            FinalOffset = FVector(-2500.0f, -500.0f, 1500.0f);
        }
    }

    const FVector CameraLocation = FocusPoint + FinalOffset;
    const FRotator CameraRotation =
        (FocusPoint - CameraLocation).Rotation();

    PC->SetInitialLocationAndRotation(CameraLocation, CameraRotation);
    PC->SetControlRotation(CameraRotation);

    if (PC->PlayerCameraManager)
    {
        PC->PlayerCameraManager->SetGameCameraCutThisFrame();
    }

    UE_LOG(LogTemp, Warning,
        TEXT("[CameraFinal] Target='%s' PlanetOrMoon=%s Focus=%s Camera=%s Offset=%s Dist=%.2f Radius=%.2f Blend=%.2f"),
        *BodyName,
        bIsPlanetOrMoon ? TEXT("true") : TEXT("false"),
        *FocusPoint.ToString(),
        *CameraLocation.ToString(),
        *FinalOffset.ToString(),
        FinalOffset.Size(),
        FoundBody.VisualRadiusUnits,
        BlendSeconds);

    if (PC->PlayerCameraManager)
    {
        UE_LOG(LogTemp, Error,
            TEXT("[FOCUS CAMERA ACTUAL] Body='%s' CameraManagerLoc=%s CameraManagerRot=%s"),
            *BodyName,
            *PC->PlayerCameraManager->GetCameraLocation().ToString(),
            *PC->PlayerCameraManager->GetCameraRotation().ToString());
    }
    return true;
}

bool ASystemSceneBuilder::ApplyCameraViewVector(
    const FVector& ViewVector,
    float BlendSeconds)
{
    UWorld* World = GetWorld();
    if (!World)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] ApplyCameraViewVector: World is null"));
        return false;
    }

    APlayerController* PC = World->GetFirstPlayerController();
    if (!PC || !PC->PlayerCameraManager)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] ApplyCameraViewVector: PlayerController or CameraManager is null"));
        return false;
    }

    FVector Direction = ViewVector;
    if (Direction.IsNearlyZero())
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] ApplyCameraViewVector: ViewVector is zero"));
        return false;
    }

    Direction.Normalize();

    const FVector CurrentLocation = PC->PlayerCameraManager->GetCameraLocation();
    const FRotator NewRotation = Direction.Rotation();

    PC->SetInitialLocationAndRotation(CurrentLocation, NewRotation);
    PC->SetControlRotation(NewRotation);

    if (PC->PlayerCameraManager)
    {
        PC->PlayerCameraManager->SetGameCameraCutThisFrame();
    }

    UE_LOG(LogTemp, Warning,
        TEXT("[SystemSceneBuilder] ApplyCameraViewVector: ViewVector=%s CameraLocation=%s Rotation=%s Blend=%.2f"),
        *ViewVector.ToString(),
        *CurrentLocation.ToString(),
        *NewRotation.ToString(),
        BlendSeconds);

    return true;
}

bool ASystemSceneBuilder::DebugFindBodyByName(const FString& BodyName) const
{
    FSpawnedSystemBody FoundBody;
    const bool bFound = FindSpawnedBodyByName(BodyName, FoundBody);

    if (bFound)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] DebugFindBodyByName: FOUND '%s' -> Actor=%s Loc=%s Parent=%s"),
            *BodyName,
            *GetNameSafe(FoundBody.Actor),
            *FoundBody.SpawnLocation.ToString(),
            *GetNameSafe(FoundBody.ParentActor));
    }
    else
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] DebugFindBodyByName: FAILED '%s'"),
            *BodyName);
    }

    return bFound;
}

bool ASystemSceneBuilder::DebugFocusCameraOnBodyByName(
    const FString& BodyName,
    const FVector& CameraOffset)
{
    UWorld* World = GetWorld();
    if (!World)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] DebugFocusCameraOnBodyByName: World is null"));
        return false;
    }

    APlayerController* PC = World->GetFirstPlayerController();
    if (!PC)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] DebugFocusCameraOnBodyByName: PlayerController is null"));
        return false;
    }

    FSpawnedSystemBody FoundBody;
    if (!FindSpawnedBodyByName(BodyName, FoundBody))
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] DebugFocusCameraOnBodyByName: no body found for '%s'"),
            *BodyName);
        return false;
    }

    const FVector FocusPoint = FoundBody.SpawnLocation;
    FVector SceneOffset = ConvertLegacyCameraOffsetToSceneOffset(CameraOffset);

    const bool bIsPlanetOrMoon =
        !FoundBody.bIsOrbit &&
        (FoundBody.bIsMoon || FoundBody.ParentActor != nullptr);

    if (bIsPlanetOrMoon)
    {
        SceneOffset *= ScaleSettings.LegacyPlanetCameraFactor;

        const float VisualRadius = FMath::Max(FoundBody.VisualRadiusUnits, 1.0f);
        const float MinPlanetCameraDistance = FMath::Max(VisualRadius * 5.0f, 2000.0f);
        const float MaxPlanetCameraDistance = FMath::Max(VisualRadius * 12.0f, 20000.0f);

        const float Dist = SceneOffset.Size();
        if (Dist > KINDA_SMALL_NUMBER)
        {
            const FVector Dir = SceneOffset.GetSafeNormal();
            const float ClampedDist = FMath::Clamp(
                Dist,
                MinPlanetCameraDistance,
                MaxPlanetCameraDistance);

            SceneOffset = Dir * ClampedDist;
        }
        else
        {
            SceneOffset = FVector(-MinPlanetCameraDistance, -MinPlanetCameraDistance * 0.20f, MinPlanetCameraDistance * 0.60f);
        }
    }

    if (SceneOffset.IsNearlyZero())
    {
        SceneOffset = FVector(-2500.0f, -500.0f, 1500.0f);
    }

    const FVector CameraLocation = FocusPoint + SceneOffset;
    const FRotator CameraRotation = (FocusPoint - CameraLocation).Rotation();

    PC->SetInitialLocationAndRotation(CameraLocation, CameraRotation);
    PC->SetControlRotation(CameraRotation);

    if (PC->PlayerCameraManager)
    {
        PC->PlayerCameraManager->SetGameCameraCutThisFrame();
    }

    UE_LOG(LogTemp, Warning,
        TEXT("[SystemSceneBuilder] DebugFocusCameraOnBodyByName: Target='%s' Focus=%s LegacyOffset=%s SceneOffset=%s VisualRadius=%.2f PlanetOrMoon=%s Camera=%s Rotation=%s"),
        *BodyName,
        *FocusPoint.ToString(),
        *CameraOffset.ToString(),
        *SceneOffset.ToString(),
        FoundBody.VisualRadiusUnits,
        bIsPlanetOrMoon ? TEXT("true") : TEXT("false"),
        *CameraLocation.ToString(),
        *CameraRotation.ToString());

    return true;
}

TSubclassOf<AActor> ASystemSceneBuilder::ResolvePlanetActorClass(EPlanetType PlanetType, bool bIsMoon) const
{
    TSubclassOf<AActor> ResultClass = nullptr;

    switch (PlanetType)
    {
    case EPlanetType::GasGiant:
        if (!bIsMoon && GasGiantPlanetActorClass)
        {
            ResultClass = GasGiantPlanetActorClass;
        }
        break;

    case EPlanetType::Barren:
        if (BarrenPlanetActorClass)
        {
            ResultClass = BarrenPlanetActorClass;
        }
        break;

    case EPlanetType::Ice:
        if (IcePlanetActorClass)
        {
            ResultClass = IcePlanetActorClass;
        }
        break;

    case EPlanetType::Terran:
        if (TerranPlanetActorClass)
        {
            ResultClass = TerranPlanetActorClass;
        }
        break;

    case EPlanetType::Volcanic:
        if (VolcanicPlanetActorClass)
        {
            ResultClass = VolcanicPlanetActorClass;
        }
        break;

    case EPlanetType::Unknown:
    default:
        break;
    }

    if (!ResultClass)
    {
        if (bIsMoon)
        {
            if (MoonActorClass)
            {
                ResultClass = MoonActorClass;
            }
            else if (BarrenPlanetActorClass)
            {
                ResultClass = BarrenPlanetActorClass;
            }
            else if (TerranPlanetActorClass)
            {
                ResultClass = TerranPlanetActorClass;
            }
        }
        else
        {
            if (TerranPlanetActorClass)
            {
                ResultClass = TerranPlanetActorClass;
            }
            else
            {
                ResultClass = PlanetActorClass;
            }
        }

        UE_LOG(LogTemp, Display,
            TEXT("[SystemSceneBuilder] ResolvePlanetActorClass FALLBACK Type=%d bIsMoon=%s -> %s"),
            (int32)PlanetType,
            bIsMoon ? TEXT("true") : TEXT("false"),
            *GetNameSafe(ResultClass.Get()));
    }
    else
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] ResolvePlanetActorClass Type=%d bIsMoon=%s -> %s"),
            (int32)PlanetType,
            bIsMoon ? TEXT("true") : TEXT("false"),
            *GetNameSafe(ResultClass.Get()));
    }

    return ResultClass;
}

EPlanetType ASystemSceneBuilder::ResolvePlanetTypeFromData(
    const FString& BodyName,
    bool bIsMoon) const
{
    UStarshatterEnvironmentSubsystem* Env = GetEnvironmentSubsystem();
    if (!Env)
    {
        return EPlanetType::Unknown;
    }

    const FString SearchName = BodyName.TrimStartAndEnd();

    if (bIsMoon)
    {
        const FMoon* Moon = Env->FindMoonMapByName(SearchName);
        if (Moon)
        {
            return Moon->PlanetType;
        }

        return EPlanetType::Barren;
    }

    const FPlanet* Planet = Env->FindPlanetMapByName(SearchName);
    if (!Planet)
    {
        return EPlanetType::Unknown;
    }

    // Explicit data wins first.
    if (Planet->PlanetType == EPlanetType::GasGiant)
    {
        return EPlanetType::GasGiant;
    }

    // Starshatter legacy data often omits PlanetType for large gas worlds.
    const bool bLooksLikeGasGiantByTexture =
        Planet->Texture.Contains(TEXT("GasGiant"), ESearchCase::IgnoreCase);

    const bool bLooksLikeGasGiantByRadius =
        Planet->Radius >= 15000000.0f; // meters: Jalah=19,100,000, Trellis=30,000,000

    if (bLooksLikeGasGiantByTexture || bLooksLikeGasGiantByRadius)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] ResolvePlanetTypeFromData: inferred GasGiant '%s' Radius=%.2f Texture='%s'"),
            *SearchName,
            Planet->Radius,
            *Planet->Texture);

        return EPlanetType::GasGiant;
    }

    return Planet->PlanetType;
}

void ASystemSceneBuilder::BuildRuntimeRegionForBody(
    const FString& BodyName,
    const FVector& BodyWorldLocation,
    AActor* BodyActor,
    float BodyVisualRadiusUnits,
    bool bIsMoon)
{
    if (!bSpawnRegionActors)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] BuildRuntimeRegionForBody: bSpawnRegionActors is false"));
        return;
    }

    if (BodyName.IsEmpty())
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] BuildRuntimeRegionForBody: BodyName is empty"));
        return;
    }

    if (!BodyActor)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] BuildRuntimeRegionForBody: BodyActor is null for '%s'"),
            *BodyName);
        return;
    }

    const float StandardRegionRadiusUnits =
        ConvertOrbitKmToSceneUnits(DefaultRegionRadiusKm, bIsMoon);

    const float GridUnits =
        ConvertOrbitKmToSceneUnits(DefaultRegionGridKm, bIsMoon);

    const float InnerRadiusUnits =
        FMath::Max(BodyVisualRadiusUnits, 1.0f);

    const float OuterRadiusUnits =
        InnerRadiusUnits + StandardRegionRadiusUnits;

    UE_LOG(LogTemp, Display,
        TEXT("[SystemSceneBuilder] BuildRuntimeRegionForBody: Body='%s' Loc=%s Inner=%.2f Outer=%.2f Grid=%.2f bIsMoon=%s BodyActor=%s BodyScale=%s"),
        *BodyName,
        *BodyWorldLocation.ToString(),
        InnerRadiusUnits,
        OuterRadiusUnits,
        GridUnits,
        bIsMoon ? TEXT("true") : TEXT("false"),
        *GetNameSafe(BodyActor),
        *BodyActor->GetActorScale3D().ToString());

    AActor* RegionActor = SpawnRegionActor(
        BodyName,
        BodyWorldLocation,
        OuterRadiusUnits,
        BodyActor);

    RegisterSpawnedRegion(
        BodyName + TEXT("_REGION"),
        BodyName,
        RegionActor,
        BodyActor,
        BodyWorldLocation,
        InnerRadiusUnits,
        OuterRadiusUnits,
        GridUnits);

    if (bEnableDebugLogs)
    {
        UE_LOG(LogTemp, Display,
            TEXT("[SystemSceneBuilder] REGION '%s_REGION' Anchor='%s' Loc=%s Inner=%.2f Outer=%.2f Grid=%.2f Actor=%s ActorScale=%s HiddenActor=%d"),
            *BodyName,
            *BodyName,
            *BodyWorldLocation.ToString(),
            InnerRadiusUnits,
            OuterRadiusUnits,
            GridUnits,
            *GetNameSafe(RegionActor),
            RegionActor ? *RegionActor->GetActorScale3D().ToString() : TEXT("NULL"),
            RegionActor ? (RegionActor->IsHidden() ? 1 : 0) : -1);
    }
}

AActor* ASystemSceneBuilder::SpawnRegionActor(
    const FString& RegionName,
    const FVector& WorldLocation,
    float OuterRadiusUnits,
    AActor* ParentActor)
{
    UWorld* World = GetWorld();
    if (!World)
    {
        UE_LOG(LogTemp, Error,
            TEXT("[SystemSceneBuilder] SpawnRegionActor: World is null for '%s'"),
            *RegionName);
        return nullptr;
    }

    FActorSpawnParameters SpawnParams;
    SpawnParams.Owner = this;
    SpawnParams.SpawnCollisionHandlingOverride =
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    const FString FullName = RegionName + TEXT("_REGION");

    AStaticMeshActor* Spawned = World->SpawnActor<AStaticMeshActor>(
        AStaticMeshActor::StaticClass(),
        WorldLocation,
        FRotator::ZeroRotator,
        SpawnParams);

    if (!Spawned)
    {
        UE_LOG(LogTemp, Error,
            TEXT("[SystemSceneBuilder] SpawnRegionActor: failed to spawn '%s'"),
            *FullName);
        return nullptr;
    }

#if WITH_EDITOR
    Spawned->SetActorLabel(FullName);
#endif

    Spawned->SetActorHiddenInGame(false);
    Spawned->SetActorEnableCollision(false);

    UStaticMeshComponent* SMC = Spawned->GetStaticMeshComponent();
    if (SMC)
    {
        SMC->SetMobility(EComponentMobility::Movable);

        static UStaticMesh* SphereMesh = nullptr;
        if (!SphereMesh)
        {
            SphereMesh = LoadObject<UStaticMesh>(
                nullptr,
                TEXT("/Engine/BasicShapes/Sphere.Sphere"));
        }

        if (SphereMesh)
        {
            SMC->SetStaticMesh(SphereMesh);
        }

        SMC->SetVisibility(true, true);
        SMC->SetHiddenInGame(true, true);
        SMC->SetCastShadow(false);
        SMC->SetCollisionEnabled(ECollisionEnabled::NoCollision);

        /*
         * IMPORTANT:
         * Visual scale goes on the mesh component only.
         * The region actor itself must stay usable as a logical anchor.
         */
        SMC->SetRelativeScale3D(FVector(OuterRadiusUnits));

        UE_LOG(LogTemp, Display,
            TEXT("[RegionDebug] %s ActorHidden=%d MeshVisible=%d MeshHiddenInGame=%d MeshScale=%s Mat=%s"),
            *FullName,
            Spawned->IsHidden() ? 1 : 0,
            SMC->IsVisible() ? 1 : 0,
            SMC->bHiddenInGame ? 1 : 0,
            *SMC->GetRelativeScale3D().ToString(),
            *GetNameSafe(SMC->GetMaterial(0)));
    }

    /*
     * IMPORTANT:
     * Do NOT scale the region actor by OuterRadiusUnits.
     * That was the source of child ship scale corruption.
     */
    Spawned->SetActorScale3D(FVector::OneVector);

    if (USceneComponent* Root = Spawned->GetRootComponent())
    {
        Root->SetWorldLocation(WorldLocation);
        Root->SetWorldRotation(FRotator::ZeroRotator);
        Root->SetWorldScale3D(FVector::OneVector);
    }

    /*
     * Keep the parent relationship, but prefer PlanetActor::RegionAnchor.
     * Since PlanetActor may still be actor-scaled for now, we force the
     * region root back to world scale 1 immediately after attach.
     */
    if (ParentActor)
    {
        if (APlanetActor* PlanetActor = Cast<APlanetActor>(ParentActor))
        {
            if (PlanetActor->RegionAnchor)
            {
                Spawned->AttachToComponent(
                    PlanetActor->RegionAnchor,
                    FAttachmentTransformRules::KeepWorldTransform);
            }
            else
            {
                Spawned->AttachToActor(
                    ParentActor,
                    FAttachmentTransformRules::KeepWorldTransform);
            }
        }
        else
        {
            Spawned->AttachToActor(
                ParentActor,
                FAttachmentTransformRules::KeepWorldTransform);
        }
    }
    else
    {
        Spawned->AttachToActor(
            this,
            FAttachmentTransformRules::KeepWorldTransform);
    }

    Spawned->SetActorLocation(WorldLocation);
    Spawned->SetActorRotation(FRotator::ZeroRotator);
    Spawned->SetActorScale3D(FVector::OneVector);

    if (USceneComponent* Root = Spawned->GetRootComponent())
    {
        Root->SetWorldLocation(WorldLocation);
        Root->SetWorldRotation(FRotator::ZeroRotator);
        Root->SetWorldScale3D(FVector::OneVector);
    }

    SpawnedActors.Add(Spawned);

    UE_LOG(LogTemp, Display,
        TEXT("[SystemSceneBuilder] Spawned region '%s' Actor=%s Loc=%s ActorScale=%s RootWorldScale=%s OuterRadiusUnits=%.2f Parent=%s"),
        *FullName,
        *GetNameSafe(Spawned),
        *Spawned->GetActorLocation().ToString(),
        *Spawned->GetActorScale3D().ToString(),
        Spawned->GetRootComponent()
        ? *Spawned->GetRootComponent()->GetComponentScale().ToString()
        : TEXT("NoRoot"),
        OuterRadiusUnits,
        *GetNameSafe(ParentActor));

    return Spawned;
}

void ASystemSceneBuilder::RegisterSpawnedBody(
    const FString& BodyName,
    AActor* Actor,
    AActor* ParentActor,
    bool bIsMoon,
    bool bIsOrbit,
    const FVector& SpawnLocation,
    float VisualRadiusUnits,
    float OrbitRadiusUnits)
{
    FSpawnedSystemBody Entry;
    Entry.BodyName = BodyName;
    Entry.Actor = Actor;
    Entry.ParentActor = ParentActor;
    Entry.bIsMoon = bIsMoon;
    Entry.bIsOrbit = bIsOrbit;
    Entry.SpawnLocation = SpawnLocation;
    Entry.VisualRadiusUnits = VisualRadiusUnits;
    Entry.OrbitRadiusUnits = OrbitRadiusUnits;

    UE_LOG(LogTemp, VeryVerbose,
        TEXT("[REGISTER BODY] Name=%s Actor=%s ActorLoc=%s SpawnLoc=%s RadiusUnits=%.2f OrbitUnits=%.2f Scale=%s IsMoon=%d IsOrbit=%d Parent=%s"),
        *BodyName,
        *GetNameSafe(Actor),
        Actor ? *Actor->GetActorLocation().ToString() : TEXT("NULL"),
        *SpawnLocation.ToString(),
        VisualRadiusUnits,
        OrbitRadiusUnits,
        Actor ? *Actor->GetActorScale3D().ToString() : TEXT("NULL"),
        bIsMoon ? 1 : 0,
        bIsOrbit ? 1 : 0,
        *GetNameSafe(ParentActor));

    SpawnedBodies.Add(Entry);
}

void ASystemSceneBuilder::RegisterSpawnedRegion(
    const FString& RegionName,
    const FString& AnchorBodyName,
    AActor* Actor,
    AActor* ParentActor,
    const FVector& SpawnLocation,
    float InnerRadiusUnits,
    float OuterRadiusUnits,
    float GridUnits)
{
    if (Actor)
    {
        Actor->SetActorLocation(SpawnLocation);
        Actor->SetActorScale3D(FVector::OneVector);

        if (USceneComponent* Root = Actor->GetRootComponent())
        {
            Root->SetWorldLocation(SpawnLocation);
            Root->SetWorldScale3D(FVector::OneVector);
        }
    }

    FSpawnedSystemRegion Entry;
    Entry.RegionName = RegionName;
    Entry.AnchorBodyName = AnchorBodyName;
    Entry.Actor = Actor;
    Entry.ParentActor = ParentActor;
    Entry.SpawnLocation = SpawnLocation;
    Entry.InnerRadiusUnits = InnerRadiusUnits;
    Entry.OuterRadiusUnits = OuterRadiusUnits;
    Entry.GridUnits = GridUnits;

    SpawnedRegions.Add(Entry);

    UE_LOG(LogTemp, Display,
        TEXT("[SystemSceneBuilder] RegisterSpawnedRegion: Region='%s' Anchor='%s' Inner=%.2f Outer=%.2f Count=%d ActorScale=%s"),
        *RegionName,
        *AnchorBodyName,
        InnerRadiusUnits,
        OuterRadiusUnits,
        SpawnedRegions.Num(),
        Actor ? *Actor->GetActorScale3D().ToString() : TEXT("NULL"));
}

bool ASystemSceneBuilder::GetRegionWorldLocationByName(
    const FString& RegionName,
    FVector& OutWorldLocation) const
{
    OutWorldLocation = FVector::ZeroVector;

    FSpawnedSystemRegion FoundRegion;
    if (!GetRegionByName(RegionName, FoundRegion))
    {
        return false;
    }

    if (FoundRegion.Actor)
    {
        OutWorldLocation = FoundRegion.Actor->GetActorLocation();
        return true;
    }

    OutWorldLocation = FoundRegion.SpawnLocation;
    return true;
}

bool ASystemSceneBuilder::GetRegionByName(
    const FString& RegionName,
    FSpawnedSystemRegion& OutRegion) const
{
    const FString SearchName = RegionName.TrimStartAndEnd();

    if (SearchName.IsEmpty())
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] GetRegionByName: empty RegionName"));
        return false;
    }

    for (const FSpawnedSystemRegion& Entry : SpawnedRegions)
    {
        const FString EntryName = Entry.RegionName.TrimStartAndEnd();

        if (EntryName.Equals(SearchName, ESearchCase::IgnoreCase))
        {
            OutRegion = Entry;

            UE_LOG(LogTemp, Warning,
                TEXT("[SystemSceneBuilder] GetRegionByName: '%s' -> Anchor='%s' Inner=%.2f Outer=%.2f"),
                *SearchName,
                *OutRegion.AnchorBodyName,
                OutRegion.InnerRadiusUnits,
                OutRegion.OuterRadiusUnits);

            return true;
        }
    }

    UE_LOG(LogTemp, Warning,
        TEXT("[SystemSceneBuilder] GetRegionByName: no match for '%s'"),
        *SearchName);

    return false;
}

void ASystemSceneBuilder::SpawnDirectionalLight()
{
    if (!GetWorld())
    {
        return;
    }

    FActorSpawnParameters Params;
    Params.Owner = this;
    Params.SpawnCollisionHandlingOverride =
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    ADirectionalLight* SunLight =
        GetWorld()->SpawnActor<ADirectionalLight>(
            ADirectionalLight::StaticClass(),
            FVector::ZeroVector,
            FRotator(-35.0f, 45.0f, 0.0f),
            Params);

    if (!SunLight)
    {
        return;
    }

    UDirectionalLightComponent* LightComp =
        SunLight->FindComponentByClass<UDirectionalLightComponent>();

    if (!LightComp)
    {
        return;
    }

    LightComp->SetMobility(EComponentMobility::Movable);
    LightComp->SetIntensity(10.0f);
    LightComp->SetLightColor(FLinearColor(1.0f, 0.95f, 0.85f));
    LightComp->SetCastShadows(false);
}

void ASystemSceneBuilder::SpawnSkyLight()
{
    // Prevent duplicate skylights
    if (SceneSkyLight)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] SpawnSkyLight: already exists"));
        return;
    }

    UWorld* World = GetWorld();
    if (!World)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] SpawnSkyLight: World is null"));
        return;
    }

    // Spawn actor
    FActorSpawnParameters Params;
    Params.Owner = this;
    Params.SpawnCollisionHandlingOverride =
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    SceneSkyLight = World->SpawnActor<ASkyLight>(
        ASkyLight::StaticClass(),
        FVector::ZeroVector,
        FRotator::ZeroRotator,
        Params);

    if (!SceneSkyLight)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] SpawnSkyLight: spawn failed"));
        return;
    }

    // Get component
    USkyLightComponent* SkyComp = SceneSkyLight->GetLightComponent();
    if (!SkyComp)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] SpawnSkyLight: SkyLightComponent missing"));
        return;
    }

    // Mobility (required for runtime scenes)
    SkyComp->SetMobility(EComponentMobility::Movable);

    // A captured black starfield supplies almost no diffuse light. Use a stable
    // neutral environment for readable hulls without brightening the sky itself.
    UTextureCube* AmbientMap = LoadObject<UTextureCube>(nullptr,
        TEXT("/Engine/MapTemplates/Sky/DaylightAmbientCubemap.DaylightAmbientCubemap"));
    if (!AmbientMap) AmbientMap = LoadObject<UTextureCube>(nullptr,
        TEXT("/Engine/EngineMaterials/DefaultCubemap.DefaultCubemap"));
    SkyComp->SourceType = AmbientMap ? ESkyLightSourceType::SLS_SpecifiedCubemap : ESkyLightSourceType::SLS_CapturedScene;
    SkyComp->Cubemap = AmbientMap;

    // Global ambient strength
    SkyComp->Intensity = 1.0f;

    SkyComp->SetLightColor(FLinearColor::White);

    // Important for space scenes (prevents weird ground lighting)
    SkyComp->bLowerHemisphereIsBlack = false;

    // Ensure it updates immediately
    SkyComp->RecaptureSky();

    UE_LOG(LogTemp, Warning,
        TEXT("[SystemSceneBuilder] SpawnSkyLight: created intensity=%.2f cubemap=%s"),
        SkyComp->Intensity, *GetNameSafe(AmbientMap));
}

void ASystemSceneBuilder::SetTemporaryCutsceneBodyScale(
    const FString& BodyName,
    float ScaleMultiplier)
{
    if (BodyName.IsEmpty() || ScaleMultiplier <= 0.0f)
    {
        return;
    }

    const FString SearchName = BodyName.TrimStartAndEnd();

    for (FSpawnedSystemBody& Body : SpawnedBodies)
    {
        if (Body.bIsOrbit || !Body.Actor)
        {
            continue;
        }

        if (!Body.BodyName.Equals(SearchName, ESearchCase::IgnoreCase))
        {
            continue;
        }

        AActor* BodyActor = Body.Actor;
        if (!BodyActor)
        {
            return;
        }

        if (!OriginalCutsceneBodyScales.Contains(BodyActor))
        {
            OriginalCutsceneBodyScales.Add(
                BodyActor,
                BodyActor->GetActorScale3D());
        }

        const FVector OriginalScale = OriginalCutsceneBodyScales[BodyActor];
        const FVector NewScale = OriginalScale * ScaleMultiplier;

        BodyActor->SetActorScale3D(NewScale);

        UE_LOG(LogTemp, Warning,
            TEXT("[SystemSceneBuilder] Cutscene body scale: Body='%s' Multiplier=%.2f Original=%s New=%s"),
            *Body.BodyName,
            ScaleMultiplier,
            *OriginalScale.ToString(),
            *NewScale.ToString());

        return;
    }

    UE_LOG(LogTemp, Warning,
        TEXT("[SystemSceneBuilder] Cutscene body scale failed: Body='%s' not found"),
        *BodyName);
}

void ASystemSceneBuilder::ResetTemporaryCutsceneBodyScales()
{
    for (TPair<TObjectPtr<AActor>, FVector>& Pair : OriginalCutsceneBodyScales)
    {
        if (Pair.Key)
        {
            Pair.Key->SetActorScale3D(Pair.Value);
        }
    }

    OriginalCutsceneBodyScales.Empty();
}
// Authored X/Y orbital plane -> simulation OtherHand -> Unreal ship frame.
AWorldScapeRoot* ASystemSceneBuilder::ConfigureJanekSurface(const FVector& Observer)
{
    auto* Globe = Cast<AWorldScapeRoot>(BodyActorMap.FindRef(TEXT("Janek")));
    if (!bMissionSpace || !IsValid(Globe)) return nullptr;
    const FVector Station = TerrainRegion::JanekStationLocalPosition();
    const FVector WorldSite = GetActorLocation() + FVector(Station.Z, Station.X, Station.Y);
    if (const auto* Grade = JanekRunwayGrade.Get(); Grade &&
        Grade->GetAttachParentActor() == Globe && Grade->GetActorLocation().Equals(WorldSite, 0.1) &&
        !Globe->IsHidden())
    {
        // Ground collision and the presentation camera both call this path.
        // The rings stream from the latest observer while runway setup stays fixed.
#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
        // A remote town survey moves the camera while the pilot stays at the base.
        if (Globe->ActorHasTag(TEXT("IsolatedTownSurvey"))) return Globe;
#endif
        Globe->OverridedPlayerPosition = GetActorLocation() + Observer;
        ScaleJanekOceanWaves(*Globe);
        return Globe;
    }

    const OrbitalBody* Body = RuntimeBodyMap.FindRef(TEXT("Janek"));
    const auto* Env = UStarshatterEnvironmentSubsystem::Get();
    const FPlanet* Planet = Env ? Env->PlanetMapByName.Find(TEXT("Janek")) : nullptr;
    if (!Body || !Planet) return nullptr;
    const auto* Site = Planet->Locations.FindByPredicate([](const FNamedBodyLocation& Location)
    {
        return Location.Name == TEXT("Janek Station") && Location.Type == ELocationType::Airbase;
    });
    if (!Site) return nullptr;

    const FVector SiteOnGlobe = PlanetSettlements::ToLocal(Site->Position);
    const FVector Up = SiteOnGlobe.GetSafeNormal();
    const FVector East = FVector::VectorPlaneProject(FVector::ForwardVector, Up).GetSafeNormal();
    const FQuat ToSurface = FRotationMatrix::MakeFromXZ(East, Up).ToQuat().Inverse();
    const FVector GlobeCenter = WorldSite - ToSurface.RotateVector(SiteOnGlobe);
    if (!Globe->GetActorLocation().Equals(GlobeCenter) || !Globe->GetActorQuat().Equals(ToSurface))
        Globe->SetActorLocationAndRotation(GlobeCenter, ToSurface);
    Globe->bOverridePlayerPosition = true;
    Globe->OverridedPlayerPosition = GetActorLocation() + Observer;
    const bool NeedsSurfaceGrade = !JanekRunwayGrade.IsValid();
    Globe->bGenerateWorldScape = true;
    Globe->bFreezeGeneration = NeedsSurfaceGrade;
    // The streaming terrain rings can span the entire virtual shadow map.
    // Keep the terrain as a receiver for aircraft and building shadows.
    Globe->TerrainCastDynamicShadow = false;
    Globe->TerrainFarShadow = false;
    Globe->bGenerateCollision = true;
    if (NeedsSurfaceGrade)
    {
        HyperForest::Install(*Globe);
        // Place runs before the first streaming tick after leaving the scaled system map.
        // Noise and protected-site coordinates must use the same physical radius.
        Globe->PlanetScaleCode=Globe->PlanetScale;
        PlanetSettlements::Place(*Globe,Planet->Locations,Globe->PlanetScale,Up*Globe->PlanetScale);
    }
    Globe->bGenerateFoliages = true;
    Globe->bEnableVolumes = true;
    Globe->SetActorHiddenInGame(false);
    UpdateJanekOrbitRendering(*Globe, false);
    ScaleJanekOceanWaves(*Globe);

    if (!JanekRunwayGrade.IsValid())
    {
        const FTransform Pose(FQuat::Identity, WorldSite, FVector(JanekSurfaceGrade::HalfWidth / 50.0));
        auto* Grade = GetWorld()->SpawnActorDeferred<AHeightMapVolume>(AHeightMapVolume::StaticClass(),
            Pose, this, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Grade) return nullptr;
        // A constant native mask cannot disappear because an imported heightmap
        // is absent, ignored, or stripped during cooking. Its only job is grading.
        auto* FlatData = NewObject<UHeightMapVolumeData>(Grade);
        FlatData->BaseWidth = FlatData->BaseHeight = 2;
        FlatData->StoredHeightMapData.Init(0, 4);
        FlatData->StoredWaterHeightMapData.Init(0, 4);
        FlatData->bIgnoreOceanHeightMap = false;
        FlatData->bIgnoreHeightMap = false;
        Grade->HeightMapData = FlatData;
        Grade->Height = true;
        Grade->HeightAlpha = false;
        Grade->OverrideHeight = true;
        // Keep the terrain two simulation metres below the runway datum.
        Grade->Altitude = static_cast<float>(SiteOnGlobe.Size() - Globe->PlanetScale + JanekSurfaceGrade::SoilHeight);
        Grade->MapHeight = 0.0f;
        // The ocean has its own LOD mesh. Grade it below the airport as well,
        // rather than letting independent water tiles cut through the soil.
        Grade->OceanHeight = true;
        Grade->OceanHeightAlpha = false;
        Grade->MinOceanHeight = FMath::Min(Globe->OceanHeight, Grade->Altitude - 20.0f);
        Grade->MaxOceanHeight = Grade->MinOceanHeight;
        Grade->UseBlending = false;
        Grade->EdgeFalloff = static_cast<float>(JanekSurfaceGrade::EdgeFraction);
        // WorldScape evaluates descending priority, with the last override winning.
        // The runway must therefore follow the lake and the demo's terrain masks.
        Grade->Priority = JanekSurfaceGrade::RunwayPriority;
        Grade->FinishSpawning(Pose);
        Grade->AttachToActor(Globe, FAttachmentTransformRules::KeepWorldTransform);
        Grade->WS_ForceRefresh();
        Globe->HeightMapVolumeList.AddUnique(Grade);
        Globe->CollisionDependantActor.AddUnique(Grade);
        JanekRunwayGrade = Grade;
        UE_LOG(LogTemp, Display, TEXT("[JanekSurface] Live WorldScape runway grade at %s, altitude %.1f m"),
            *WorldSite.ToString(), Grade->Altitude);
    }

    if (!JanekRunwayFoliageMask.IsValid())
    {
        const FTransform Pose(FQuat::Identity, WorldSite, FVector(JanekSurfaceGrade::BaseExclusionHalfWidth / 50.0));
        auto* Mask = GetWorld()->SpawnActorDeferred<AFoliageMaskVolume>(AFoliageMaskVolume::StaticClass(),
            Pose, this, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (Mask)
        {
            Mask->MaskAll = true;
            Mask->UseBlending = false;
            Mask->FinishSpawning(Pose);
            Mask->AttachToActor(Globe, FAttachmentTransformRules::KeepWorldTransform);
            Mask->WS_ForceRefresh();
            Globe->FoliageMaskList.AddUnique(Mask);
            JanekRunwayFoliageMask = Mask;
        }
    }

    if (!JanekRunwayLake.IsValid())
    {
        auto* Data = LoadObject<UHeightMapVolumeData>(nullptr,
            TEXT("/Game/Models/Universe/Planets/Janek/HM_Janek.HM_Janek"));
        if (Data)
        {
            // The low basin is east of the runway. Only the water elevation
            // is overridden here, so the same terrain still defines the shore.
            const FVector BasinCenter = WorldSite + FVector(8000.0, 0.0, 0.0);
            const FTransform Pose(FQuat::Identity, BasinCenter, FVector(180.0));
            auto* Lake = GetWorld()->SpawnActorDeferred<AHeightMapVolume>(AHeightMapVolume::StaticClass(),
                Pose, this, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
            if (Lake)
            {
                Lake->HeightMapData = Data;
                Lake->OceanHeight = true;
                Lake->OceanHeightAlpha = false;
                Lake->MinOceanHeight = 150.0f;
                Lake->MaxOceanHeight = 150.0f;
                Lake->EdgeFalloff = 0.20f;
                Lake->Priority = JanekSurfaceGrade::LakePriority;
                Lake->FinishSpawning(Pose);
                Lake->AttachToActor(Globe, FAttachmentTransformRules::KeepWorldTransform);
                Lake->WS_ForceRefresh();
                Globe->HeightMapVolumeList.AddUnique(Lake);
                JanekRunwayLake = Lake;
            }
        }
    }
    // WorldScape skips sorting for short lists and rotated globes. Keep the
    // canonical list in evaluation order too, so mesh jobs and height queries agree.
    if (NeedsSurfaceGrade)
    {
        Globe->HeightMapVolumeList.Sort([](const AHeightMapVolume& A, const AHeightMapVolume& B)
        {
            return A.Priority > B.Priority;
        });
        // Discard orbital/pre-grade LODs. All replacement jobs must capture the
        // completed runway volume, not the former mountainous surface.
        Globe->WS_ForceRegenerate_WS(true);
    }
    Globe->bFreezeGeneration = false;
    if (NeedsSurfaceGrade)
    {
        auto* Clearance=Globe->FindComponentByClass<UJanekRunwayClearanceComponent>();
        if(!Clearance)
        {
            Clearance=NewObject<UJanekRunwayClearanceComponent>(Globe);
            Globe->AddInstanceComponent(Clearance);
            Clearance->RegisterComponent();
        }
        Clearance->Protect(WorldSite,JanekSurfaceGrade::BaseExclusionHalfWidth);
    }
    return Globe;
}

void ASystemSceneBuilder::UpdateMissionSpace(const FVector& SectorOrigin, const FVector& Observer, const Orbital* FocusBody, const FVector& CameraForwardUE, bool bSurfaceView, bool bNativeTerrainView)
{
    // Streaming teardown can detach this actor before the next presentation update.
    if (!IsValid(GetWorld()) || IsActorBeingDestroyed()) return;
    if (!bMissionSpace)
    {
        ResetTemporaryCutsceneBodyScales();
        bMissionSpace = true;
        for (const FSpawnedSystemBody& Entry : SpawnedBodies)
        {
            AActor* BodyActor = Entry.Actor.Get();
            if (!IsValid(BodyActor)) continue;
            if (Entry.bIsOrbit)
            {
                MissionHiddenActors.Add(BodyActor, BodyActor->IsHidden());
                BodyActor->SetActorHiddenInGame(true);
                continue;
            }
            BodyActor->Tags.AddUnique(TEXT("MissionNavigationTarget"));
            MissionBodyTransforms.Add(BodyActor, BodyActor->GetActorTransform());
            if (BodyActor->ActorHasTag(JanekWorldScapeTag))
                SetJanekPresentationRadius(*BodyActor, 5400000.0, true);
            MissionBodyParents.Add(BodyActor, BodyActor->GetAttachParentActor());
            // Detach before changing any body scales: planets/moons must not
            // inherit their parent's new astronomical scale.
        }
        for (const auto& Pair : MissionBodyTransforms)
            if (AActor* BodyActor = Pair.Key.Get()) BodyActor->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
#if WITH_EDITOR
        // In uncooked play a turn can expose an entire star's worth of
        // unrequested mesh shaders. Submit shared resources once at entry.
        TSet<FMaterialResource*> OrbitalMaterials;
#endif
        for (const auto& Pair : MissionBodyTransforms)
        {
            AActor* BodyActor = Pair.Key.Get();
            if (!BodyActor || BodyActor->ActorHasTag(JanekWorldScapeTag)) continue;
            double SurfaceRadius = 0;
            TArray<UStaticMeshComponent*> Meshes;
            BodyActor->GetComponents<UStaticMeshComponent>(Meshes);
            for (UStaticMeshComponent* Mesh : Meshes)
            {
                if (!Mesh || !Mesh->GetStaticMesh() || !Mesh->IsVisible() || Mesh->bHiddenInGame) continue;
#if WITH_EDITOR
                if (!GUsingNullRHI && !FPlatformProperties::RequiresCookedData())
                {
                    for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
                    {
                        UMaterialInterface* Material = Mesh->GetMaterial(Slot);
                        auto* Resource = Material ? Material->GetMaterialResource(GMaxRHIShaderPlatform) : nullptr;
                        if (!Resource || OrbitalMaterials.Contains(Resource)) continue;
                        OrbitalMaterials.Add(Resource);
                        Resource->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::Normal);
                    }
                }
#endif
                // Minimum extent excludes thin ring planes. Measure actual BP
                // geometry rather than treating an actor scale as a radius.
                const FVector Extent = Mesh->GetStaticMesh()->GetBounds().BoxExtent * Mesh->GetComponentScale().GetAbs();
                SurfaceRadius = FMath::Max(SurfaceRadius, Extent.GetMin());
            }
            if (SurfaceRadius > UE_SMALL_NUMBER) MissionBodyRadii.Add(BodyActor, SurfaceRadius);
            else UE_LOG(LogTemp, Warning, TEXT("[MissionSpace] No visible sphere mesh to calibrate '%s'"), *BodyActor->GetName());
        }
        for (const FSpawnedSystemRegion& Entry : SpawnedRegions)
            if (AActor* RegionActor = Entry.Actor.Get())
            {
                MissionHiddenActors.Add(RegionActor, RegionActor->IsHidden());
                RegionActor->SetActorHiddenInGame(true);
            }
    }
    if (bSurfaceView || bNativeTerrainView)
    {
        HideOrbitalWeather();
        UpdateFocusedWorldScape(nullptr, FVector::ZeroVector, nullptr);
        if (bSurfaceView)
            ConfigureJanekSurface(Observer);
        if (SurfaceHiddenActors.IsEmpty())
        {
            auto Hide = [this](AActor* Actor)
            {
                if (!IsValid(Actor) || Actor->ActorHasTag(JanekWorldScapeTag)) return;
                SurfaceHiddenActors.Add(Actor, Actor->IsHidden());
                Actor->SetActorHiddenInGame(true);

            };
            for (const auto& Pair : MissionBodyTransforms) Hide(Pair.Key.Get());
            for (TActorIterator<AActor> It(GetWorld()); It; ++It)
                if (It->ActorHasTag(TEXT("OrbitalBackdrop"))) Hide(*It);
        }
        return;
    }
    RestoreOrbitalBackdrop();
    // Keep local ships at simulation scale (1 UE unit per simulation metre).
    // Very distant bodies use view-relative proxies: distance AND radius
    // receive the same factor, preserving apparent size without huge vertices.
    // Observer MUST be the active legacy cinematic camera position while that
    // camera is the view target, not the player ship's position.
    constexpr double BackgroundDistance = 1.0e8;
    const FVector Eye = GetActorLocation() + Observer;
    for (const auto& Pair : RuntimeBodyMap)
    {
        OrbitalBody* Body = Pair.Value;
        const auto* Found = BodyActorMap.Find(Pair.Key);
        AActor* BodyActor = Found ? Found->Get() : nullptr;
        if (!Body || !IsValid(BodyActor)) continue;
        // Active body: use the *same* focus position as CameraManager::Orbit().
        // Its Rep()->Location() and camera.Pos() are expressed in the same
        // legacy camera frame. The former orbital-body translation subtracted
        // SectorOrigin and used a different axis map; the viewport then looked
        // away from the rendered planet despite the correct body: target.
        const bool bFocused = (FocusBody == static_cast<const Orbital*>(Body));
        const FVector BodyLocal = (bFocused && Body->Rep())
            ? FVector(Body->Rep()->Location().Z, Body->Rep()->Location().X, Body->Rep()->Location().Y)
            : PlanetSettlements::ToLocal(Body->Location() - SectorOrigin);
        const FVector Delta = BodyLocal - Observer;
        const double Distance = Delta.Size();
        const double Projection = Distance > BackgroundDistance ? BackgroundDistance / Distance : 1.0;
        if (BodyActor->ActorHasTag(JanekWorldScapeTag))
        {
            // Keep the globe and its surface marker in the same mission frame.
            // An observer-relative minimum distance moves the globe out of the
            // flight path and sends it behind the observer when the bearing flips.
            if (auto* Globe = Cast<AWorldScapeRoot>(BodyActor); Globe && Globe->bGenerateCollision)
            {
                Globe->PredictedContact.Reset();
                Globe->bGenerateCollision = false;
                Globe->bGenerateFoliages = false;
                if(auto* Clearance=Globe->FindComponentByClass<UJanekRunwayClearanceComponent>())Clearance->StopProtection();
                if (auto* Mask = JanekRunwayFoliageMask.Get()) Mask->Destroy();
                JanekRunwayFoliageMask.Reset();
                if (auto* Grade = JanekRunwayGrade.Get())
                {
                    Globe->CollisionDependantActor.Remove(Grade);
                    Globe->HeightMapVolumeList.Remove(Grade);
                    Grade->Destroy();
                }
                JanekRunwayGrade.Reset();
                if (auto* Lake = JanekRunwayLake.Get()) { Globe->HeightMapVolumeList.Remove(Lake); Lake->Destroy(); }
                JanekRunwayLake.Reset();
            }
            if (auto* Globe = Cast<AWorldScapeRoot>(BodyActor))
            {
                Globe->bOverridePlayerPosition = true;
                Globe->OverridedPlayerPosition = Eye;
                UpdateJanekOrbitRendering(*Globe, true);
                ScaleJanekOceanWaves(*Globe);
            }
            BodyActor->SetActorLocationAndRotation(GetActorLocation() + PlanetSettlements::ToLocal(Body->Location() - SectorOrigin),
                FRotator::ZeroRotator);
            continue;
        }
        const FVector ProjectedLocation = Eye + Delta * Projection;
        const double* MeasuredRadius = MissionBodyRadii.Find(BodyActor);
        const FTransform* Original = MissionBodyTransforms.Find(BodyActor);
        if (MeasuredRadius && Original && *MeasuredRadius > UE_DOUBLE_SMALL_NUMBER)
        {
            // Keep the focus-aware legacy camera projection intact, but prevent
            // an oversized imported planet proxy from enveloping the camera.
            // Clamp relative to its projected camera distance; no actors are
            // hidden, unloaded, recreated, or destroyed here.
            const double MaximumRadius = Distance * Projection * 0.28;
            const double NominalRadius = Body->Radius() * Projection;
            const double DesiredRadius = FMath::Min(NominalRadius, MaximumRadius);
            {
                // Propagate one final transform to the flare and surface children.
                // End the scope before reading their updated world bounds below.
                FScopedMovementUpdate Batch(BodyActor->GetRootComponent());
                BodyActor->SetActorLocation(ProjectedLocation);
                BodyActor->SetActorScale3D(Original->GetScale3D() * (DesiredRadius / *MeasuredRadius));
            }

            // Imported planet Blueprints can scale their mesh components
            // independently of the root. Measure the rendered sphere after
            // applying the nominal actor scale. The minimum mesh extent
            // excludes thin ring planes from the radius measurement.
            double ActualSphereRadius = 0.0;
            TArray<UStaticMeshComponent*> PlanetMeshes;
            BodyActor->GetComponents<UStaticMeshComponent>(PlanetMeshes);
            for (UStaticMeshComponent* Mesh : PlanetMeshes)
            {
                if (!IsValid(Mesh) || !Mesh->GetStaticMesh() || !Mesh->IsVisible() || Mesh->bHiddenInGame)
                    continue;
                const FVector Extent = Mesh->GetStaticMesh()->GetBounds().BoxExtent * Mesh->GetComponentScale().GetAbs();
                ActualSphereRadius = FMath::Max(ActualSphereRadius, Extent.GetMin());
            }
            if (MaximumRadius > UE_DOUBLE_SMALL_NUMBER && ActualSphereRadius > MaximumRadius)
            {
                const double Correction = MaximumRadius / ActualSphereRadius;
                BodyActor->SetActorScale3D(BodyActor->GetActorScale3D() * Correction);
                static TSet<FString> LoggedClamps;
                if (!LoggedClamps.Contains(Pair.Key))
                {
                    LoggedClamps.Add(Pair.Key);
                    UE_LOG(LogTemp, Display,
                        TEXT("[Phase9PlanetProxyRadiusClamp] Body='%s' Focused=%d Distance=%.1f SphereRadius=%.1f AllowedRadius=%.1f Correction=%.9f"),
                        *Pair.Key, bFocused ? 1 : 0, Distance * Projection,
                        ActualSphereRadius, MaximumRadius, Correction);
                }
            }
        }

        else
        {
            BodyActor->SetActorLocation(ProjectedLocation);
        }

        if (bFocused)
        {
            // Phase 9: log the first frames of EACH body, rather than burning the
            // entire diagnostic budget on the opening Solus shot.
            static const Orbital* LastLoggedFocus = nullptr;
            static int32 FramesOnFocus = 0;
            if (LastLoggedFocus != FocusBody)
            {
                LastLoggedFocus = FocusBody;
                FramesOnFocus = 0;
            }
            ++FramesOnFocus;
            if (FramesOnFocus <= 5 || FramesOnFocus % 120 == 0)
            {
                const FVector ToBody = (BodyActor->GetActorLocation() - Eye).GetSafeNormal();
                const FVector Forward = CameraForwardUE.GetSafeNormal();
                const double FacingDot = Forward.IsNearlyZero()
                    ? -2.0 : FVector::DotProduct(ToBody, Forward);
                FVector VisualCenter = FVector::ZeroVector;
                FVector VisualExtent = FVector::ZeroVector;
                BodyActor->GetActorBounds(false, VisualCenter, VisualExtent, true);
                const double ScreenHalfAngle = FMath::RadiansToDegrees(FMath::Atan2(
                    VisualExtent.Size(), FMath::Max((BodyActor->GetActorLocation() - Eye).Size(), 1.0)));
                UE_LOG(LogTemp, Display,
                    TEXT("[Phase9PlanetFocusDetail] Body='%s' Frame=%d HasRep=%d Hidden=%d Camera=%s Focus=%s Delta=%.1f SimRadius=%.1f Projection=%.7f VisualRadius=%.1f HalfAngleDeg=%.2f FacingDot=%.5f ActorWorld=%s MeshCenter=%s"),
                    *Pair.Key, FramesOnFocus, Body->Rep() ? 1 : 0,
                    BodyActor->IsHidden() ? 1 : 0, *Observer.ToString(), *BodyLocal.ToString(),
                    Distance, Body->Radius(), Projection, VisualExtent.Size(),
                    ScreenHalfAngle, FacingDot, *BodyActor->GetActorLocation().ToString(), *VisualCenter.ToString());
            }
        }
    }
    UpdateFocusedWorldScape(FocusBody, Eye, &SectorOrigin);
    UpdateOrbitalWeather(Eye, CameraForwardUE);
}

bool ASystemSceneBuilder::GetFocusedMissionBodyWorldLocation(const Orbital* FocusBody, FVector& OutLocation, FString& OutName, AActor** OutActor) const
{
    if (!FocusBody || !bMissionSpace)
        return false;
    for (const auto& Pair : RuntimeBodyMap)
    {
        if (static_cast<const Orbital*>(Pair.Value) != FocusBody)
            continue;
        const auto* Found = BodyActorMap.Find(Pair.Key);
        AActor* Actor = Found ? Found->Get() : nullptr;
        if (!IsValid(Actor))
            return false;
        OutLocation = Actor->GetActorLocation();
        OutName = Pair.Key;
        if (OutActor) *OutActor = Actor;
        return true;
    }
    return false;
}

void ASystemSceneBuilder::UpdateFocusedWorldScape(const Orbital* FocusBody, const FVector& Eye, const FVector* SectorOrigin)
{
    AActor* Proxy = nullptr;
    FVector Center = FVector::ZeroVector;
    FString Name;
    if (FocusBody)
        GetFocusedMissionBodyWorldLocation(FocusBody, Center, Name, &Proxy);
    const auto* Director = Starshatter::GetInstance();
    auto* Runtime = Sim::GetSim();
    const auto* Mission = Runtime ? Runtime->GetMission() : nullptr;
    const bool bCinematic = Mission && Mission->GetIdentity() == 100 &&
        (OfflineCutsceneExport::IsRequested() || (Director && Director->InCutscene()));
    if (SectorOrigin && bCinematic && (!Proxy || Name == TEXT("Borova")))
    {
        // Borova's scripted orbit is outside the normal descent handoff distance.
        // Use the legacy camera's focused pose when the director frames the planet.
        if (auto* Borova = BodyActorMap.FindRef(TEXT("Borova")).Get())
        {
            const auto* Body = RuntimeBodyMap.FindRef(TEXT("Borova"));
            if (Body && Borova->IsA<APlanetActor>())
            {
                if (!Proxy)
                    Center = GetActorLocation() + PlanetSettlements::ToLocal(Body->Location() - *SectorOrigin);
                if (FVector::Distance(Eye, Center) < Body->Radius() * 6.0)
                {
                    Proxy = Borova;
                    Name = TEXT("Borova");
                }
            }
        }
    }
    if (SectorOrigin && !Proxy)
    {
        double NearestAltitude = TNumericLimits<double>::Max();
        for (const auto& Pair : RuntimeBodyMap)
        {
            const auto* Body = Pair.Value;
            auto* Candidate = BodyActorMap.FindRef(Pair.Key).Get();
            if (!Body || !IsValid(Candidate) || !Candidate->IsA<APlanetActor>()) continue;
            const FVector CandidateCenter = GetActorLocation() + PlanetSettlements::ToLocal(Body->Location() - *SectorOrigin);
            const double Altitude = FVector::Distance(Eye, CandidateCenter) - Body->Radius();
            if (Altitude <= 0 || Altitude >= Body->Radius() * 0.08 || Altitude >= NearestAltitude) continue;
            NearestAltitude = Altitude;
            Proxy = Candidate;
            Center = CandidateCenter;
            Name = Pair.Key;
        }
    }
    const auto* Env = UStarshatterEnvironmentSubsystem::Get();
    const auto* Planet = Env && IsValid(Proxy) ? Env->FindPlanetMapByName(Name) : nullptr;
    const auto* Moon = Env && IsValid(Proxy) && !Planet ? Env->FindMoonMapByName(Name) : nullptr;
    const FString Profile = Planet ? Planet->WorldScapeProfile : Moon ? Moon->WorldScapeProfile : FString();
    const auto* Body = RuntimeBodyMap.FindRef(Name);
    const double Radius = Body ? Body->Radius() : 0.0;
    const double Altitude = FVector::Distance(Eye, Center) - Radius;
    const bool bNearSurface = Radius > 0 && Altitude > 0 && Altitude < Radius * 0.08;
    const bool bBorovaOrbit = bCinematic && Name == TEXT("Borova") && Altitude > 0 && Altitude < Radius * 5.0;
    if (!bBorovaOrbit && (!bNearSurface || Profile.IsEmpty() || Profile == TEXT("Janek") || Profile == TEXT("GasGiant")))
        Proxy = nullptr;

    if (FocusedWorldProxy.Get() != Proxy)
    {
        if (auto* Previous = FocusedWorldProxy.Get()) Previous->SetActorHiddenInGame(false);
        if (auto* Previous = FocusedWorldScape.Get()) Previous->Destroy();
        FocusedWorldProxy.Reset();
        FocusedWorldScape.Reset();
    }
    if (!Proxy) return;
    if (!FocusedWorldScape.IsValid())
    {
        const TCHAR* NoiseName = Profile == TEXT("Ice") ? TEXT("IceWorld") :
            Profile == TEXT("Volcanic") ? TEXT("LavaWorld") :
            Profile == TEXT("Barren") ? TEXT("Mars") : TEXT("Tectonics1");
        auto* Noise = LoadObject<UWorldScapeNoiseClass>(nullptr, *FString::Printf(
            TEXT("/WorldScape/Ressources/Noise/%s.%s"), NoiseName, NoiseName));
        auto* Template = LoadClass<AWorldScapeRoot>(nullptr, JanekPlanetClassPath);
        if (!Noise || !Template) return;
        const FTransform Pose(Proxy->GetActorQuat(), Center);
        auto* Globe = GetWorld()->SpawnActorDeferred<AWorldScapeRoot>(Template, Pose, this);
        if (!Globe) return;
        SetJanekPresentationRadius(*Globe, Radius, true);
        Globe->WorldScapeNoise = Noise;
        if (!bBorovaOrbit)
        {
            Globe->SurfaceClimateTable = HyperPlanetClimate::BuildSurfaceTable(LastResolvedName,Name);
            if (Globe->SurfaceClimateTable && (Planet || Moon))
            {
                PlanetSettlements::Reserve(*Globe,Planet ? Planet->Locations : Moon->Locations,Radius);
            }
        }
        if (!bCinematic) HyperForest::Install(*Globe);
        Globe->Seed = static_cast<int32>(FCrc::StrCrc32(*Name) & MAX_int32);
        Globe->bOcean = bBorovaOrbit || Profile == TEXT("Temperate");
        if (bBorovaOrbit)
        {
            // WorldScape caches this value as an integer when detecting changes.
            Globe->NoiseIntensity = FMath::RoundToFloat(Globe->NoiseIntensity * 0.72f);
            Globe->OceanHeight = -Globe->NoiseIntensity * 0.22f;
            if (auto* Surface = LoadObject<UMaterialInterface>(nullptr,
                TEXT("/Game/Models/Universe/Planets/Borova/M_BorovaOrbitalSurface.M_BorovaOrbitalSurface")))
            {
                auto* OrbitalSurface = UMaterialInstanceDynamic::Create(Surface, Globe);
                OrbitalSurface->SetVectorParameterValue(TEXT("BorovaCenter"),
                    FLinearColor(static_cast<float>(Center.X), static_cast<float>(Center.Y), static_cast<float>(Center.Z)));
                Globe->TerrainMaterial.MaterialsLod.Reset();
                Globe->TerrainMaterial.DefaultMaterial = OrbitalSurface;
                Globe->bOcean = false;
            }
            Globe->LodResolution = FMath::Min(Globe->LodResolution, 64);
            Globe->OceanLodResolution = FMath::Min(Globe->OceanLodResolution, 64);
            if (auto* Atmosphere = Globe->FindComponentByClass<USkyAtmosphereComponent>())
            {
                Atmosphere->SetAtmosphereHeight(static_cast<float>(Radius * 0.009 / 100000.0));
                Atmosphere->SetRayleighScattering(FLinearColor(0.105f, 0.215f, 0.41f));
            }
        }
        Globe->PredictedContact.Reset();
        Globe->bGenerateCollision = false;
        Globe->bGenerateFoliages = false;
        Globe->bOverridePlayerPosition = true;
        Globe->OverridedPlayerPosition = Eye;
        Globe->FinishSpawning(Pose);
        if (bBorovaOrbit)
        {
            // The orbital proxies use material lighting. Give the procedural
            // terrain and atmosphere a real sun for the establishing shot.
            auto* Sun = NewObject<UDirectionalLightComponent>(Globe, TEXT("BorovaCinematicSun"));
            Sun->SetupAttachment(Globe->GetRootComponent());
            Sun->SetIntensity(5.8f);
            Sun->SetLightColor(FLinearColor(1.0f, 0.95f, 0.86f));
            Sun->SetCastShadows(false);
            Sun->SetAtmosphereSunLight(true);
            Globe->AddInstanceComponent(Sun);
            Sun->RegisterComponent();
        }
        FocusedWorldScape = Globe;
        FocusedWorldProxy = Proxy;
        Proxy->SetActorHiddenInGame(true);

        if (!Planet && !Moon) return;
        const auto& Locations = Planet ? Planet->Locations : Moon->Locations;
        PlanetSettlements::Place(*Globe,Locations,Radius);
    }
    if (auto* Globe = FocusedWorldScape.Get())
    {
        Globe->SetActorLocationAndRotation(Center, Proxy->GetActorQuat());
        // Shared surface proxies can survive a region transition. Change the
        // query state only at that boundary, never scan the districts per tick.
        auto* Active=Runtime ? Runtime->GetActiveRegion() : nullptr;
        const bool Ground=!bCinematic && Active && Active->GetTerrain() &&
            Active->GetOrbitalRegion() && Active->GetOrbitalRegion()->Primary()==Body;
        static const FName GroundQueries(TEXT("GroundSettlementQueries"));
        if (Ground!=Globe->Tags.Contains(GroundQueries))
        {
            PlanetSettlements::SetSurfaceCollision(*Globe,Ground);
            if (Ground) Globe->Tags.Add(GroundQueries);
            else Globe->Tags.Remove(GroundQueries);
        }
        Globe->OverridedPlayerPosition = Eye;
        // Keep the existing sector cache through small altitude oscillations.
        // Protected sites are masked in body coordinates before sector placement.
        const bool bCanScatter = !bCinematic && Globe->SurfaceClimateTable &&
            Globe->SurfaceClimateTable->bVegetated && Altitude < (Globe->bGenerateFoliages ? 1800. : 1200.);
        if (Globe->bGenerateFoliages != bCanScatter) Globe->bGenerateFoliages = bCanScatter;
        if (bBorovaOrbit)
        {
            if (auto* Surface = Cast<UMaterialInstanceDynamic>(Globe->TerrainMaterial.DefaultMaterial))
                Surface->SetVectorParameterValue(TEXT("BorovaCenter"),
                    FLinearColor(static_cast<float>(Center.X), static_cast<float>(Center.Y), static_cast<float>(Center.Z)));
            if (auto* Sun = FindObject<UDirectionalLightComponent>(Globe, TEXT("BorovaCinematicSun")))
            {
                const bool bEstablishingShot = FocusBody && FocusBody == Body;
                Sun->SetVisibility(bEstablishingShot);
                if (bEstablishingShot)
                    Sun->SetWorldRotation(FRotator(12.0, 32.0, 0.0).RotateVector(Center - Eye).Rotation());
            }
        }
    }
}

void ASystemSceneBuilder::RestoreOrbitalBackdrop()
{
    for (const auto& Pair : SurfaceHiddenActors)
        if (AActor* Actor = Pair.Key.Get()) Actor->SetActorHiddenInGame(Pair.Value);
    SurfaceHiddenActors.Reset();
}

void ASystemSceneBuilder::EndMissionSpace()
{
    RestoreOrbitalBackdrop();
    HideOrbitalWeather();
    if (!bMissionSpace) return;
    UpdateFocusedWorldScape(nullptr, FVector::ZeroVector, nullptr);
    bMissionSpace = false;
    if (auto* Globe = Cast<AWorldScapeRoot>(BodyActorMap.FindRef(TEXT("Janek"))))
    {
        Globe->PredictedContact.Reset();
        Globe->bGenerateCollision = false;
        Globe->bGenerateFoliages = false;
        Globe->bOverridePlayerPosition = false;
        if (auto* Grade = JanekRunwayGrade.Get())
        {
            Globe->CollisionDependantActor.Remove(Grade);
            Globe->HeightMapVolumeList.Remove(Grade);
        }
        if (auto* Lake = JanekRunwayLake.Get()) Globe->HeightMapVolumeList.Remove(Lake);
    }
    if (auto* Grade = JanekRunwayGrade.Get()) Grade->Destroy();
    JanekRunwayGrade.Reset();
    if (auto* Lake = JanekRunwayLake.Get()) Lake->Destroy();
    JanekRunwayLake.Reset();
    if (auto* Mask = JanekRunwayFoliageMask.Get()) Mask->Destroy();
    JanekRunwayFoliageMask.Reset();
    for (const auto& Pair : MissionBodyTransforms)
        if (AActor* BodyActor = Pair.Key.Get()) BodyActor->SetActorTransform(Pair.Value);
    for (const auto& Pair : MissionBodyParents)
        if (AActor* BodyActor = Pair.Key.Get())
            if (AActor* ParentActor = Pair.Value.Get()) BodyActor->AttachToActor(ParentActor, FAttachmentTransformRules::KeepWorldTransform);
    for (const auto& Pair : MissionHiddenActors)
        if (AActor* HiddenActor = Pair.Key.Get()) HiddenActor->SetActorHiddenInGame(Pair.Value);
    MissionBodyTransforms.Empty(); MissionBodyParents.Empty();
    for (const FSpawnedSystemBody& Entry : SpawnedBodies)
        if (AActor* BodyActor = Entry.Actor.Get(); BodyActor && BodyActor->ActorHasTag(JanekWorldScapeTag))
        {
            if (auto* Globe = Cast<AWorldScapeRoot>(BodyActor))
                UpdateJanekOrbitRendering(*Globe, false);
            for (auto* Component:BodyActor->GetComponentsByTag(UInstancedStaticMeshComponent::StaticClass(),TEXT("SurfaceSettlements")))
                Component->DestroyComponent();
            SetJanekPresentationRadius(*BodyActor, Entry.VisualRadiusUnits, false);
        }
    MissionBodyRadii.Empty(); MissionHiddenActors.Empty();
}

bool ASystemSceneBuilder::GetMissionBodyInfo(AActor* Actor, FString& Name, FString& Type, FVector& AuthoredLocation, FString& ImagePath) const
{
    if (!bMissionSpace || !IsValid(Actor)) return false;
    for (const auto& Pair : BodyActorMap)
    {
        if (Pair.Value.Get() != Actor) continue;
        OrbitalBody* const* Body = RuntimeBodyMap.Find(Pair.Key);
        if (!Body || !*Body) return false;
        Name = Pair.Key;
        Type = (*Body)->GetType() == Orbital::MOON ? TEXT("Moon") :
            ((*Body)->GetType() == Orbital::STAR ? TEXT("Star") : TEXT("Planet"));
        AuthoredLocation = (*Body)->Location();
        if ((*Body)->GetType() == Orbital::STAR) {
            const TCHAR* ClassToken = nullptr;
            switch ((*Body)->GetSubtype()) {
            case Star::O: ClassToken = TEXT("O"); break;
            case Star::B: ClassToken = TEXT("B"); break;
            case Star::A: ClassToken = TEXT("A"); break;
            case Star::F: ClassToken = TEXT("F"); break;
            case Star::G: ClassToken = TEXT("G"); break;
            case Star::K: ClassToken = TEXT("K"); break;
            case Star::M: ClassToken = TEXT("M"); break;
            default: break; // Retain authored map for special stellar classes.
            }
            if (ClassToken) {
                ImagePath = FString::Printf(TEXT("/Game/GameData/Galaxy/StarIcons/Star%s_map.Star%s_map"), ClassToken, ClassToken);
                return true;
            }
        }
        FString TextureName = ANSI_TO_TCHAR((*Body)->GetMapName());
        if (TextureName.IsEmpty()) TextureName = ANSI_TO_TCHAR((*Body)->GetTextureName());
        TextureName.ReplaceInline(TEXT("\\"), TEXT("/"));
        int32 Slash = INDEX_NONE;
        if (TextureName.FindLastChar(TCHAR('/'), Slash)) TextureName = TextureName.Mid(Slash+1);
        int32 Dot = INDEX_NONE;
        if (TextureName.FindLastChar(TCHAR('.'), Dot)) TextureName = TextureName.Left(Dot);
        ImagePath = TextureName.IsEmpty() ? FString() : FString::Printf(TEXT("/Game/UI/PlanetMap/%s.%s"), *TextureName, *TextureName);
        return true;
    }
    return false;
}
