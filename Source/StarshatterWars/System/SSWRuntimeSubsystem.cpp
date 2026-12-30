
#include "SSWRuntimeSubsystem.h"
#include "../Util/PerformanceCapture.h"
#include "MuzzleFlashExplosionActor.h"
#include "DebrisActor.h"
#include "NiagaraSystem.h"
#include "RuntimeShipVisualLifetime.h"
#include "AgentCatalogSubsystem.h"
#include "SurfaceFlightRoute.h"
#include "BoltVisualPoolSubsystem.h"
#include "CarrierActor.h"
#include "FlightDeck.h"
#include "Mission.h"
#include "LocalGameStateSubsystem.h"
#include "SSWSessionLobbyGameMode.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "WeaponBlueprintResolver.h"
#include "WeaponDesignRegistry.h"
#include "DynamicRHI.h"
#include "FighterActor.h"
#include "MissionElement.h"
#include "ShipVisualCatalog.h"
#include "JanekStationShipActor.h"
#include "EagleShipActor.h"
#include "MissileFlightPresentation.h"
#include "MissileActor.h"
#include "GameFramework/MovementComponent.h"
#include "Components/PrimitiveComponent.h"
#include "StarshatterInputBindings.h"
#include "StarshatterKeyboardSettings.h"
#include "StarshatterSettingsSaveSubsystem.h"
#include "NativeTerrainActor.h"
#include "WorldPresentationScale.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "SimShot.h"
#include "ProjectilePresentationList.h"
#include "NativeAsteroidActor.h"
#include "DebrisActor.h"
#include "Debris.h"
#include "Asteroid.h"
#include "Sensor.h"
#include "WeaponDesign.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "BeamWeaponActor.h"
#include "BoltWeaponActor.h"
#include "Graphic.h"

#include "Math/RandomStream.h"
#include "SimElement.h"
#include "CombatGroup.h"
#include "CombatUnit.h"

#include "SystemSceneBuilder.h"
#include "PlanetActor.h"
#include "ZodiacShipActor.h"
#include "Components/StaticMeshComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/IConsoleManager.h"

#include "OrbitalRegion.h"
#include "Orbital.h"

#include "Starshatter.h"

#include "Game.h"
#include "WaypointActor.h"
#include "Instruction.h"
#include "Terrain.h"
#include "TerrainRegion.h"
#include "WorldScapeRoot.h"
#include "HyperPlanetClimate.h"
#include "SimContact.h"
#include "WaypointArrival.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Sim.h"
#include "TimerSubsystem.h"
#include "Engine/GameInstance.h"
#include "SimRegion.h"
#include "SimUniverse.h"
#include "Galaxy.h"
#include "Campaign.h"
#include "CameraManager.h"
#include "SSWCameraManager.h"
#include "SSWLegacyCameraViewActor.h"
#include "Camera.h"
#include "EventDispatch.h"
#include "HUDView.h"
#include "Blueprint/UserWidget.h"
#include "GameFramework/PlayerController.h"
#include "Framework/Application/SlateApplication.h"

#include "AudioConfig.h"
#include "UIButton.h"
#include "PlayerCharacter.h"
#include "HUDSounds.h"

#include "MultiController.h"
#include "Keyboard.h"
#include "Joystick.h"

#include "MusicManager.h"

#include "Ship.h"
#include "CombatRoster.h"

#include "RadioTraffic.h"
#include "RadioView.h"
#include "RadioVox.h"
#include "QuantumView.h"
#include "TacticalView.h"
#include "Tickable.h"

#include "Kismet/KismetSystemLibrary.h"

#include "ShipActor.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "ShipDesignRegistry.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "EngineUtils.h"


#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

static bool IsJanekSurface(SimRegion* Region)
{
    return Region && Region->GetTerrain() && FCStringAnsi::Stricmp(Region->GetName(), "Janek Station") == 0;
}

// A native heightfield owns the ground view even before the flight camera
// takes over, and while the player is on foot. Don't stream an orbital
// WorldScape proxy underneath the local surface on each camera handoff.
static bool UsesNativeGroundView(SimRegion* Region)
{
    if (!Region || !Region->GetTerrain() || !Region->GetTerrain()->HasHeightfield() ||
        IsJanekSurface(Region)) return false;
#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
    // The remote camera surveys the planet, far outside the airfield heightfield.
    static const bool RemoteSurvey = FApp::IsUnattended() &&
        FParse::Param(FCommandLine::Get(), TEXT("JanekApronProbe")) &&
        FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_TOWN_WALK")) == TEXT("1");
    if (RemoteSurvey) return false;
#endif
    return true;
}

DEFINE_LOG_CATEGORY_STATIC(LogSSWRuntime, Log, All);

void USSWRuntimeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);

    UE_LOG(LogSSWRuntime, Log, TEXT("[RUNTIME] Initialize"));
}

void USSWRuntimeSubsystem::Deinitialize()
{
    if(GetGameInstance())if(auto* State=GetGameInstance()->GetSubsystem<ULocalGameStateSubsystem>())State->SaveAtExit();
    EndMissionPresentation();
    UE_LOG(LogSSWRuntime, Log, TEXT("[RUNTIME] Deinitialize"));

    StopRuntime();

    if (SimInstance)
    {
        if (UWorld* World = GetWorld())
            if (auto* State = World->GetGameState<ASSWSessionGameState>()) State->UnbindSimulation(*SimInstance);
        delete SimInstance;
        SimInstance = nullptr;
    }

    if (RuntimeInput)
    {
        delete RuntimeInput;
        RuntimeInput = nullptr;
    }

    if (LegacyGame)
    {
        delete LegacyGame;
        LegacyGame = nullptr;
    }

    HUDSounds::Close();
    RadioVox::Close();
    Super::Deinitialize();
}

bool USSWRuntimeSubsystem::Init()
{
    if (!LegacyGame)
    {
        UE_LOG(LogSSWRuntime, Log, TEXT("[RUNTIME] Creating Starshatter runtime bridge."));
        LegacyGame = new Starshatter();
    }

    if (!LegacyGame)
    {
        UE_LOG(LogSSWRuntime, Error, TEXT("[RUNTIME] Failed to create Starshatter runtime bridge."));
        return false;
    }

    return LegacyGame->Init();
}

bool USSWRuntimeSubsystem::InitGame()
{
    if (bRuntimeInitialized)
        return true;

    SetPaused(false);
    UE_LOG(LogSSWRuntime, Log, TEXT("[RUNTIME] InitGame"));

    FMath::RandInit(static_cast<int32>(FPlatformTime::Cycles()));

    if (GetWorld() && GetWorld()->GetNetMode() == NM_DedicatedServer)
    {
        Ship::Initialize();
        CombatRoster::Initialize();
        Campaign::Initialize();
        CreateWorld();
        bRuntimeInitialized = true;
        SetPaused(true);
        return true;
    }

    AudioConfig::Initialize();

    InitMouse();

    UIButton::Initialize();
    EventDispatch::Create();
    PlayerCharacter::Initialize();
    HUDSounds::Initialize(GetGameInstance());

    RuntimeInput = new MultiController();

    Keyboard* KeyboardController = new Keyboard();
    RuntimeInput->AddController(KeyboardController);

#if PLATFORM_WINDOWS
    ActivateKeyboardLayout(GetKeyboardLayout(0), 0);
#endif

    Joystick* JoystickController = new Joystick();
    JoystickController->SetSensitivity(15, 5000);
    RuntimeInput->AddController(JoystickController);

    Joystick::EnumerateDevices();
    if (auto* Save=GetGameInstance()->GetSubsystem<UStarshatterSettingsSaveSubsystem>())
    {
        Save->RestoreJoystickBindings(KeyCfg);
        Save->RestoreGameOptions();
    }


    MapKeys();

    /*
        Runtime must not load files:
            - no key.cfg
            - no sys.def
            - no wep.def

        Boot/DataSubsystem must fill the tables/registries before this point.
    */

    MusicManager::Initialize();

    if (bNoSplash)
    {
        Ship::Initialize();
        CombatRoster::Initialize();
        Campaign::Initialize();
    }
    else
    {
        SetupSplash();
    }

    CreateWorld();

    TimeMark = Game::GetGameTime();
    Minutes = 0;

    bRuntimeInitialized = true;

    UE_LOG(LogSSWRuntime, Log, TEXT("[RUNTIME] InitGame complete."));

    return true;
}

void USSWRuntimeSubsystem::InitMouse()
{
    UE_LOG(LogSSWRuntime, Log,
        TEXT("[RUNTIME] InitMouse skipped - Unreal PlayerController owns mouse input."));
}

void USSWRuntimeSubsystem::CreateWorld()
{
    UE_LOG(LogSSWRuntime, Log, TEXT("[RUNTIME] CreateWorld"));

    RadioTraffic::Initialize();
    if (!GetWorld() || GetWorld()->GetNetMode() != NM_DedicatedServer)
    {
        RadioView::Initialize();
        RadioVox::Initialize(this);
        QuantumView::Initialize();
        TacticalView::Initialize();
    }

    if (!SimInstance)
    {
        SimInstance = new Sim(RuntimeInput);
        SimInstance->SetNetworkWorld(GetWorld());
        SimInstance->OnMissionUnloading.AddUObject(this, &USSWRuntimeSubsystem::HandleMissionUnloading);

        UE_LOG(LogSSWRuntime, Log,
            TEXT("[RUNTIME] World Created. Sim=%p Input=%p"),
            SimInstance,
            RuntimeInput);
    }

    CamDir = CameraManager::GetInstance();

    UE_LOG(LogSSWRuntime, Log,
        TEXT("[RUNTIME] CameraManager=%p"),
        CamDir);
}

void USSWRuntimeSubsystem::StartRuntime()
{
    if (bRuntimeRunning)
        return;

    if (!bRuntimeInitialized)
    {
        if (!InitGame())
            return;
    }

    RuntimeTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
        FTickerDelegate::CreateUObject(
            this,
            &USSWRuntimeSubsystem::TickRuntime
        )
    );

    bRuntimeRunning = true;
	SetPaused(false);

    UE_LOG(LogSSWRuntime, Log, TEXT("[RUNTIME] Game loop started."));
}

void USSWRuntimeSubsystem::StopRuntime()
{
    if (!bRuntimeRunning)
        return;

    FTSTicker::GetCoreTicker().RemoveTicker(RuntimeTickerHandle);
    RuntimeTickerHandle.Reset();

    bRuntimeRunning = false;
    Game::SetFrameClock(0,TimeCompression,true);

    UE_LOG(LogSSWRuntime, Log, TEXT("[RUNTIME] Game loop stopped."));
}

bool USSWRuntimeSubsystem::TickRuntime(float DeltaSeconds)
{
    LastDeltaSeconds = DeltaSeconds;
    if (GameMode == EGameMode::PLAY && TimeCompression > 1 && !CanAccelerateTravel())
        SetTimeCompression(1);
    const float SimulationDelta = GameMode == EGameMode::PLAY && TimeCompression > 1
        ? FMath::Min(DeltaSeconds, 0.1f) : DeltaSeconds;
    Game::SetFrameClock(SimulationDelta, TimeCompression, bPaused);

    GameLoop();

    return true;
}

void USSWRuntimeSubsystem::EnsureMfdPanels()
{
}

void USSWRuntimeSubsystem::OnSensorRangeUp()
{
    if (!SimInstance) return;
    if (UWorld* World = GetWorld())
        if (APlayerController* PC = World->GetFirstPlayerController())
            if (!(StarshatterInputBindings::IsModifierDown(PC,TEXT("Shift"))))
                return;
    if (Ship* Player = SimInstance->GetPlayerShip())
        if (Sensor* S = Player->GetSensor())
            S->IncreaseRange();
}

void USSWRuntimeSubsystem::OnSensorRangeDown()
{
    if (!SimInstance) return;
    if (UWorld* World = GetWorld())
        if (APlayerController* PC = World->GetFirstPlayerController())
            if (!(StarshatterInputBindings::IsModifierDown(PC,TEXT("Shift"))))
                return;
    if (Ship* Player = SimInstance->GetPlayerShip())
        if (Sensor* S = Player->GetSensor())
            S->DecreaseRange();
}

void USSWRuntimeSubsystem::GameLoop()
{
    if (UWorld* World = GetWorld(); World && World->GetNetMode() == NM_DedicatedServer)
    {
        auto* State = World->GetGameState<ASSWSessionGameState>();
        if (!State) return;
        if (auto* Environment = GetGameInstance()->GetSubsystem<UStarshatterEnvironmentSubsystem>())
            Environment->TickEnvironmentTime(bPaused ? 0.0 : Game::FrameTime());

        if (SimInstance)
        {
            State->BindSimulation(*SimInstance);
            if (!bPaused && SimInstance->GetMission()) SimInstance->ExecFrame(Game::FrameTime());
            State->PublishSimulation(*SimInstance, World->GetTimeSeconds());
        }
        State->PublishGalaxy(World->GetTimeSeconds());
        return;
    }
    if (UWorld* World = GetWorld())
    {
        if (APlayerController* PC = World->GetFirstPlayerController())
        {
            static bool bRangeBound = false;
            if (!bRangeBound)
                bRangeBound = true;
            const bool bMod = StarshatterInputBindings::IsModifierDown(PC,TEXT("Shift"));
            const bool bUp = PC->IsInputKeyDown(StarshatterInputBindings::ResolvedKey(TEXT("SSW_SensorRangeUp"),EKeys::RightBracket));
            const bool bDown = PC->IsInputKeyDown(StarshatterInputBindings::ResolvedKey(TEXT("SSW_SensorRangeDown"),EKeys::LeftBracket));
            static bool bWasUp = false, bWasDown = false;
            if (bMod && SimInstance)
            {
                if (Ship* Player = SimInstance->GetPlayerShip())
                {
                    if (Sensor* S = Player->GetSensor())
                    {
                        if (bUp && !bWasUp) S->IncreaseRange();
                        if (bDown && !bWasDown) S->DecreaseRange();
                    }
                }
            }
            bWasUp = bUp;
            bWasDown = bDown;
            float MX = 0.f, MY = 0.f;
            if (!PC->GetMousePosition(MX, MY))
            {
                const FVector2D Cursor = FSlateApplication::Get().GetCursorPos();
                MX = Cursor.X;
                MY = Cursor.Y;
            }
            Mouse::SetState(
                (int)MX, (int)MY,
                PC->IsInputKeyDown(EKeys::LeftMouseButton) ? 1 : 0,
                PC->IsInputKeyDown(EKeys::RightMouseButton) ? 1 : 0);
        }
    }

    EventDispatch* ED = EventDispatch::GetInstance();
    if (ED)
    {
        ED->Dispatch();
    }

    UWorld* World = GetWorld();
    auto* SessionState = World && World->GetNetMode() != NM_Client
        ? World->GetGameState<ASSWSessionGameState>() : nullptr;
    if (SessionState && SimInstance) SessionState->BindSimulation(*SimInstance);
    UpdateWorld();
    if (SessionState) SessionState->PublishGalaxy(World->GetTimeSeconds());
    if (SessionState && SimInstance)
        SessionState->PublishSimulation(*SimInstance, World->GetTimeSeconds());
    GameState();
    UpdateScreen();
    CollectStats();
}

const FPlanetClimateSample* USSWRuntimeSubsystem::GetActiveGroundClimate() const
{
    Sim* Simulation = Sim::GetSim();
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    Terrain* Ground = Region ? Region->GetTerrain() : nullptr;
    const ANativeTerrainActor* Surface = NativeTerrain.Get();
    return Ground && Surface ? Surface->GetSurfaceClimate(Ground->GetRegion()) : nullptr;
}

void USSWRuntimeSubsystem::UpdateWorld()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_UpdateWorld);
    double Seconds = Game::FrameTime();
    const bool bAcceleratedTravel = GameMode == EGameMode::PLAY && TimeCompression > 1 &&
        SimInstance && SimInstance->GetMission() && !bPaused;
    // Advance the authoritative universe clock once, using the same simulation
    // delta as physics. Environment's independent tick defers while we run.
    if (auto* Env=UStarshatterEnvironmentSubsystem::Get())
    {
        const bool bCampaignScreen = GameMode == EGameMode::MENU ||
            GameMode == EGameMode::CMPN || GameMode == EGameMode::PLAN;
        if (!bAcceleratedTravel) Env->TickEnvironmentTime(bCampaignScreen ? Game::GUITime() : Seconds);
    }

    Galaxy* GalaxyInstance = Galaxy::GetInstance();
    if (GalaxyInstance)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(SSW_AdvanceGalaxy);
        static TAutoConsoleVariable<int32> BackgroundOrbitCadence(TEXT("ssw.Galaxy.BackgroundOrbitCadence"), 1,
            TEXT("Refresh distant standalone systems periodically and evaluate their positions on demand."));
        const UWorld* World = GetWorld();
        const bool bUseCadence = BackgroundOrbitCadence.GetValueOnGameThread() != 0 && GameMode == EGameMode::PLAY
            && SimInstance && World && World->GetNetMode() == NM_Standalone;
        SimRegion* Region = bUseCadence ? SimInstance->GetActiveRegion() : nullptr;
        GalaxyInstance->ExecFrame(Region ? Region->GetSystem() : nullptr);
    }

    Campaign* CampaignInstance = Campaign::GetCampaign();
    if (CampaignInstance)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(SSW_AdvanceCampaign);
        CampaignInstance->ExecFrame();
    }

    const auto ConfigureLiveJanek = [this](SimRegion* Region) -> AWorldScapeRoot*
    {
        auto* Builder = MissionPresentationBuilder.Get();
        if (!Builder || !IsJanekSurface(Region))
            return nullptr;

        const Ship* Pilot = SimInstance->GetPlayerShip();
        const FVector Observer = Pilot ? ConvertLegacyShipLocationToUE(Pilot->GetLocation()) : FVector::ZeroVector;
        auto* Surface = Builder->ConfigureJanekSurface(Observer);
        Region->GetTerrain()->SetLiveSurface(Surface, GetVisualLocationForRegion(Region, FVector::ZeroVector));
        if (Surface)
        {
            const FVector PilotWorld = Builder->GetActorLocation() + Observer;
            Surface->PredictedContact = Pilot ? HyperPlanetClimate::PredictContact(PilotWorld,
                ConvertLegacyShipLocationToUE(Pilot->GetVelocity()),
                double(Surface->CollisionResolution)*Surface->CollisionTriangleSize,
                FVector::Dist(PilotWorld,Surface->GetActorLocation())-Surface->PlanetScale) : TOptional<FVector>();
        }
        if (!bPaused && Surface && !bSurfaceFlightPlanPrepared)
            PrepareSurfaceFlightPlan(Region);
        return Surface;
    };
    const auto PresentSurface = [&](SimRegion* Region, AWorldScapeRoot* LiveJanek, double ClimateSeconds)
    {
        Terrain* LocalTerrain = LiveJanek && IsJanekSurface(Region) ? nullptr : Region->GetTerrain();
        if((LocalTerrain || Region->GetTerrain()) && !NativeTerrain.IsValid() && GetWorld())NativeTerrain=GetWorld()->SpawnActor<ANativeTerrainActor>();
        if (auto* Surface = NativeTerrain.Get())
        {
            // Keep the pilot's environment independent of external camera cuts.
            const Ship* ObserverShip=SimInstance->GetPlayerShip();
            if ((!ObserverShip || ObserverShip->GetRegion()!=Region) && CamDir &&
                CamDir->GetViewObject() && CamDir->GetViewObject()->GetRegion()==Region)
                ObserverShip=CamDir->GetViewObject();
            const FVector Observer = ObserverShip ? ObserverShip->GetLocation() : FVector::ZeroVector;
            const FVector RegionOrigin = GetVisualLocationForRegion(Region, FVector::ZeroVector);
            Surface->UpdateSurfaceClimate(Region->GetTerrain(), Observer, RegionOrigin, ClimateSeconds, LiveJanek);
            const TerrainRegion* TerrainDefinition = Region->GetTerrain() ? Region->GetTerrain()->GetRegion() : nullptr;
            Surface->SetSurfaceSky(TerrainDefinition != nullptr, !LiveJanek,
                TerrainDefinition ? static_cast<float>(TerrainDefinition->SurfaceSunIntensity()) : 4.f);
            Surface->UpdateTerrain(LocalTerrain, Observer, RegionOrigin);
        }
    };

    // The initial ground view can be paused for mission UI. Seed the sky
    // once, without advancing simulation, forecasts or flight instructions.
    if (SimInstance && SimInstance->GetMission() && bPaused)
    {
        SimRegion* Region=SimInstance->GetActiveRegion();
        Terrain* TerrainModel=Region ? Region->GetTerrain() : nullptr;
        if (TerrainModel && TerrainModel->GetRegion() &&
            (!NativeTerrain.IsValid() || !NativeTerrain->GetSurfaceClimate(TerrainModel->GetRegion())))
        {
            auto* Live=ConfigureLiveJanek(Region);
            if (Live || !IsJanekSurface(Region)) PresentSurface(Region,Live,0.);
        }
    }

    if (SimInstance && SimInstance->GetMission() && !bPaused)
    {
        const uint32 BeforeTime =
            Game::GetGameTime();

        SimRegion* PreviousRegion = SimInstance->GetActiveRegion();
        AWorldScapeRoot* LiveJanek = ConfigureLiveJanek(PreviousRegion);

        auto* Timer = GetGameInstance() ? GetGameInstance()->GetSubsystem<UTimerSubsystem>() : nullptr;
        if (bAcceleratedTravel)
        {
            constexpr double MaxStep = 1.0 / 60.0;
            const int32 Steps = FMath::Max(1, FMath::CeilToInt(Seconds / MaxStep));
            const double Step = Seconds / Steps;
            Ship* Pilot = SimInstance->GetPlayerShip();
            Instruction* RoutePoint = Pilot->GetNextNavPoint();
            SimRegion* Region = Pilot->GetRegion();
            Seconds = 0.0;
            for (int32 Index = 0; Index < Steps; ++Index)
            {
                Game::SetSimulationStep(Step, TimeCompression);
                if (auto* Env = UStarshatterEnvironmentSubsystem::Get()) Env->TickEnvironmentTime(Step);
                if (Timer) Timer->ManualMissionTick(static_cast<float>(Step));
                SimInstance->ExecFrame(Step);
                Seconds += Step;

                Ship* Current = SimInstance->GetPlayerShip();
                if (TimeCompression == 1 || Current != Pilot || !CanAccelerateTravel() ||
                    Current->GetRegion() != Region || Current->GetNextNavPoint() != RoutePoint)
                {
                    SetTimeCompression(1);
                    break;
                }
            }
            Game::SetSimulationStep(Seconds, TimeCompression);
        }
        else
        {
            if (Timer) Timer->ManualMissionTick(static_cast<float>(Seconds));
            TRACE_CPUPROFILER_EVENT_SCOPE(SSW_AdvanceSimulation);
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
            const double SimStart = SSWPerformanceCapture::bMeasureDeckSim ? FPlatformTime::Seconds() : 0.;
#endif
            SimInstance->ExecFrame(Seconds);
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
            if (SimStart)
                SSWPerformanceCapture::DeckSimSeconds += FPlatformTime::Seconds() - SimStart;
#endif
        }
        if (PreviousRegion != SimInstance->GetActiveRegion() && IsJanekSurface(PreviousRegion))
            PreviousRegion->GetTerrain()->SetLiveSurface(nullptr, FVector::ZeroVector);
        UpdateAsteroidVisuals();
        UpdateCombatVisuals(Seconds, bPaused);
        if(SimRegion* Region=SimInstance->GetActiveRegion())
        {
            // A transit can change the active region inside ExecFrame. Pick
            // the sky and terrain for the destination before the first frame
            // renders, so native and WorldScape atmospheres never overlap.
            if (Region != PreviousRegion)
                LiveJanek = ConfigureLiveJanek(Region);
            PresentSurface(Region,LiveJanek,Seconds);
        }
        WaypointRefreshSeconds += Seconds;
        if (WaypointRefreshSeconds >= 0.25) { WaypointRefreshSeconds = 0; UpdateMissionWaypoints(); }

        const uint32 AfterTime =
            Game::GetGameTime();

        UE_LOG(LogSSWRuntime, VeryVerbose,
            TEXT("[RuntimeSubsystem::UpdateWorld] Sim::ExecFrame DeltaMS=%d GameTime=%u Regions=%d"),
            (int32)(AfterTime - BeforeTime),
            AfterTime,
            SimInstance->GetRegions().size());
    }

    RefreshShipPresentationRegion();

    bool bPresentationCameraSynced = false;
    if (CamDir)
    {
        // Exactly one legacy camera simulation update per UpdateWorld().
        CamDir->ExecFrame(Seconds);
        // Phase 9: defer viewport synchronization until mission-body projection
        // is updated below. This avoids looking at previous-frame body transforms.
    }

    // Launch camera diagnosis only. Does not change any view targets or transforms.
    // Report the actual PlayerController camera during the ALERT pre-launch screen.
    if (SimInstance && SimInstance->GetMission())
    {
        Ship* DiagnosticPlayer = SimInstance->GetPlayerShip();
        if (DiagnosticPlayer && DiagnosticPlayer->GetFlightPhase() == EOPSMode::ALERT)
        {
            static uint32 LaunchCameraProbeCounter = 0;
            if ((LaunchCameraProbeCounter++ % 180) == 0)
            {
                if (UWorld* DiagnosticWorld = GetWorld())
                {
                    if (APlayerController* DiagnosticPC = DiagnosticWorld->GetFirstPlayerController())
                    {
                        AActor* ActiveTarget = DiagnosticPC->GetViewTarget();
                        FVector ActualPosition = FVector::ZeroVector;
                        FRotator ActualRotation = FRotator::ZeroRotator;
                        DiagnosticPC->GetPlayerViewPoint(ActualPosition, ActualRotation);
                        UE_LOG(LogSSWRuntime, Warning,
                            TEXT("[PRELAUNCH_CAMERA_DIAG] Ship='%hs' ViewTarget='%s' Class='%s' CameraPosition=%s CameraRotation=%s LegacyMode=%d LegacyShip='%s'"),
                            DiagnosticPlayer->GetName(),
                            IsValid(ActiveTarget) ? *ActiveTarget->GetName() : TEXT("<null>"),
                            IsValid(ActiveTarget) ? *ActiveTarget->GetClass()->GetName() : TEXT("<null>"),
                            *ActualPosition.ToString(),
                            *ActualRotation.ToString(),
                            CamDir ? CamDir->GetMode() : -1,
                            (CamDir && CamDir->GetShip()) ? ANSI_TO_TCHAR(CamDir->GetShip()->GetName()) : TEXT("<null>"));
                    }
                }
            }
        }
    }

    // Mission bodies are camera-relative proxies during legacy cinematics.
    // The camera may be millions of simulation units from the player CameraPod.
    // Using the player ship as the projection origin makes distant planets the
    // wrong size and places them at the wrong bearing in the active view.
    // Run after CameraManager::ExecFrame so the camera pose is current.
    // Cinematic camera updates can run while runtime simulation is paused.
    // Keep the planetary presentation synced whenever the mission exists.
    if (SimInstance && SimInstance->GetMission())
    {
        // Phase 9: a cutscene can spawn its system builder without calling
        // BeginMissionPresentation(). Do not call that method here: it invokes
        // EndMissionPresentation() and would destroy otherwise working ship visuals.
        // Recover only for an active legacy cinematic view.
        ASystemSceneBuilder* Builder = MissionPresentationBuilder.Get();
        if (!IsValid(Builder))
        {
            if (UWorld* World = GetWorld())
            {
                if (APlayerController* PC = World->GetFirstPlayerController())
                {
                    const ASSWLegacyCameraViewActor* Passive =
                        Cast<ASSWLegacyCameraViewActor>(PC->GetViewTarget());
                    const ASSWCameraManager* Compat =
                        Cast<ASSWCameraManager>(PC->GetViewTarget());
                    const bool bLegacyCinematic = IsValid(Passive) ||
                        (IsValid(Compat) && Compat->IsLegacyViewBridgeEnabled());
                    if (bLegacyCinematic && CamDir && CamDir->GetCamera())
                    {
                        for (TActorIterator<ASystemSceneBuilder> It(World); It; ++It)
                        {
                            ASystemSceneBuilder* Candidate = *It;
                            if (!IsValid(Candidate) || Candidate->GetSpawnedBodies().IsEmpty())
                                continue;
                            Builder = Candidate;
                            MissionPresentationBuilder = Builder;
                            UE_LOG(LogSSWRuntime, Display,
                                TEXT("[Phase9PlanetBuilderRecovery] Builder='%s' Bodies=%d Paused=%d"),
                                *Builder->GetName(), Builder->GetSpawnedBodies().Num(), bPaused ? 1 : 0);
                            break;
                        }
                    }
                }
            }
        }
        if (IsValid(Builder))
        {
            if (SimRegion* ActiveRegion = SimInstance->GetActiveRegion())
            {
                Builder->EnsureMissionSystem(ActiveRegion->GetSystem());
                if(auto* Agents=GetGameInstance()->GetSubsystem<UAgentCatalogSubsystem>())
                    Agents->CompleteCampaignDeploymentOnArrival();
                Ship* PlayerShip = SimInstance->GetPlayerShip();
                FVector Observer = PlayerShip
                    ? ConvertLegacyShipLocationToUE(PlayerShip->GetLocation())
                    : FVector::ZeroVector;
                bool bCameraObserver = false;
                if (UWorld* World = GetWorld())
                {
                    if (APlayerController* PC = World->GetFirstPlayerController())
                    {
                        const ASSWLegacyCameraViewActor* PassiveView =
                            Cast<ASSWLegacyCameraViewActor>(PC->GetViewTarget());
                        ASSWCameraManager* CompatView =
                            Cast<ASSWCameraManager>(PC->GetViewTarget());
                        bCameraObserver = IsValid(PassiveView) ||
                            (IsValid(CompatView) && CompatView->IsLegacyViewBridgeEnabled());
                    }
                }
                if (bCameraObserver && CamDir && CamDir->GetCamera())
                {
                    // Same local camera location used by SyncLegacyCameraView.
                    // The builder adds its own world-space origin.
                    Observer = ConvertLegacyShipLocationToUE(CamDir->GetCamera()->Pos());
                }
                // Match the orbital camera focus to the same legacy Rep()->Location()
                // that CameraManager::Orbit() uses for LookAt().
                const Orbital* FocusBody = (bCameraObserver && CamDir)
                    ? CamDir->GetViewOrbital() : nullptr;
                {
                    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_PresentOrbitalScene);
                    Builder->UpdateMissionSpace(ActiveRegion->GetLocation(), Observer, FocusBody,
                        (bCameraObserver && CamDir && CamDir->GetCamera())
                            ? ConvertLegacyShipLocationToUE(CamDir->GetCamera()->vpn())
                            : FVector::ZeroVector, IsJanekSurface(ActiveRegion),
                        !FocusBody && UsesNativeGroundView(ActiveRegion));
                }

                // Projection must precede final camera aim and viewport copy.
                // SyncLegacyCameraView handles ship/station orbit clearance and
                // the currently focused body's final presentation alignment.
                if (bCameraObserver)
                {
                    SyncLegacyCameraView();
                    bPresentationCameraSynced = true;
                }

                // Frame these scripted orbits in the same coordinates as their
                // updated planet proxies, without changing the simulation camera.
                if (bCameraObserver && FocusBody && CamDir && CamDir->GetCamera())
                {
                    FVector FocusWorld;
                    FString FocusName;
                    if (Builder->GetFocusedMissionBodyWorldLocation(FocusBody, FocusWorld, FocusName) &&
                        (FocusName.Equals(TEXT("Trellis"), ESearchCase::IgnoreCase) ||
                         FocusName.Equals(TEXT("Jalah"), ESearchCase::IgnoreCase) ||
                         FocusName.Equals(TEXT("Jarnell"), ESearchCase::IgnoreCase)))
                    {
                        UWorld* CameraWorld = GetWorld();
                        APlayerController* ViewPC = CameraWorld ? CameraWorld->GetFirstPlayerController() : nullptr;
                        ASSWLegacyCameraViewActor* PassiveView = ViewPC
                            ? Cast<ASSWLegacyCameraViewActor>(ViewPC->GetViewTarget()) : nullptr;
                        ASSWCameraManager* CompatibilityView = ViewPC
                            ? Cast<ASSWCameraManager>(ViewPC->GetViewTarget()) : nullptr;
                        if (IsValid(PassiveView) || (IsValid(CompatibilityView) && CompatibilityView->IsLegacyViewBridgeEnabled()))
                        {
                            const Camera* CameraState = CamDir->GetCamera();
                            // The planet proxy uses the builder's observer coordinates.
                            // Ship presentation units would move the camera 100 times farther away.
                            const FVector CameraWorldPosition = Builder->GetActorLocation() + Observer;
                            const FVector NewForward = (FocusWorld - CameraWorldPosition).GetSafeNormal();
                            if (!NewForward.IsNearlyZero())
                            {
                                FVector NewUp = ConvertLegacyShipLocationToUE(CameraState->vup()).GetSafeNormal();
                                if (FMath::Abs(FVector::DotProduct(NewUp, NewForward)) > 0.99)
                                    NewUp = FVector::UpVector;
                                if (FMath::Abs(FVector::DotProduct(NewUp, NewForward)) > 0.99)
                                    NewUp = FVector::RightVector;
                                const FVector NewRight = FVector::CrossProduct(NewUp, NewForward).GetSafeNormal();
                                if (IsValid(PassiveView))
                                    PassiveView->ApplyLegacyView(CameraWorldPosition, NewForward, NewRight, NewUp);
                                else
                                    CompatibilityView->ApplyLegacyView(CameraWorldPosition, NewForward, NewRight, NewUp);
                                static FString LastCorrectedBody;
                                if (LastCorrectedBody != FocusName)
                                {
                                    UE_LOG(LogSSWRuntime, Display,
                                        TEXT("[Phase9PlanetAimCorrection] Body='%s' Camera=%s Actor=%s"),
                                        *FocusName, *CameraWorldPosition.ToString(), *FocusWorld.ToString());
                                    LastCorrectedBody = FocusName;
                                }
                            }
                        }
                    }
                }

                static int32 CameraScaleProbeCount = 0;
                if (bCameraObserver && CameraScaleProbeCount++ < 5)
                {
                    const FVector PlayerUE = PlayerShip
                        ? ConvertLegacyShipLocationToUE(PlayerShip->GetLocation())
                        : FVector::ZeroVector;
                    UE_LOG(LogSSWRuntime, Display,
                        TEXT("[Phase9CameraScale] CameraRelative=1 ObserverUE=%s PlayerUE=%s BuilderWorld=%s"),
                        *Observer.ToString(), *PlayerUE.ToString(),
                        *Builder->GetActorLocation().ToString());
                }
            }
        }
    }
    // Preserve the ordinary ship camera path when no mission builder exists.
    if (CamDir && !bPresentationCameraSynced)
        SyncLegacyCameraView();

}

void USSWRuntimeSubsystem::SyncLegacyCameraView()
{
    // Step 2 is opt-in until the cutscene event dispatcher uses CameraManager.
    // Never advance CameraManager from here (UpdateWorld already did so).
    UWorld* World = GetWorld();
    if (!World || !CamDir || !CamDir->GetCamera())
        return;

    APlayerController* PC = World->GetFirstPlayerController();
    if (!PC)
        return;

    // New passive UE view is preferred for legacy-driven cutscenes.
    // Existing ASSWCameraManager remains an opt-in compatibility target.
    ASSWLegacyCameraViewActor* PassiveView =
        Cast<ASSWLegacyCameraViewActor>(PC->GetViewTarget());
    ASSWCameraManager* CompatibilityView =
        Cast<ASSWCameraManager>(PC->GetViewTarget());
    if (!IsValid(PassiveView) &&
        (!IsValid(CompatibilityView) || !CompatibilityView->IsLegacyViewBridgeEnabled()))
        return;

    AZodiacShipActor* Cabin = nullptr;
    const Starshatter* Stars = Starshatter::GetInstance();
    if (IsValid(PassiveView) && Stars && Stars->InCutscene() && CamDir->GetMode() == CameraManager::MODE_COCKPIT)
    {
        Ship* Focus = CamDir->GetViewObject();
        if (!Focus) Focus = CamDir->GetShip();
        if (Focus) Cabin = Cast<AZodiacShipActor>(Focus->GetNativePresentation());
    }
    if (CinematicZodiac.Get() != Cabin)
    {
        if (auto* PreviousCabin = CinematicZodiac.Get()) PreviousCabin->SetCinematicFlightDeck(false);
        CinematicZodiac = Cabin;
    }
    if (Cabin && Cabin->SetCinematicFlightDeck(true))
    {
        const FTransform View = Cabin->GetCinematicFlightDeckView();
        const FQuat Rotation = View.GetRotation();
        const float NearClip = FMath::Max(.05f, static_cast<float>(View.GetScale3D().GetAbsMin()));
        PassiveView->ApplyLegacyView(View.GetLocation(), Rotation.GetForwardVector(), Rotation.GetRightVector(),
            Rotation.GetUpVector(), NearClip);
        PassiveView->FollowZodiacFlightDeck(Cabin);
        return;
    }

    const Camera* LegacyCamera = CamDir->GetCamera();
    // The port's existing simulation-to-UE permutation is (X,Y,Z)->(Z,X,Y).
    // Positions also require the presentation world's region origin; do not
    // use only ConvertLegacyShipLocationToUE() for a world-space camera pose.
    SimRegion* CameraRegion = SimInstance ? SimInstance->GetActiveRegion() : nullptr;
    // The active presentation region is intentionally shared with the builder.
    // A cutscene changes regions but does not unload or respawn any UE actor.
    FVector UnrealPosition = GetVisualLocationForRegion(CameraRegion, LegacyCamera->Pos());
    FVector UnrealForward = ConvertLegacyShipLocationToUE(LegacyCamera->vpn());
    const FVector UnrealRight = ConvertLegacyShipLocationToUE(LegacyCamera->vrt());
    FVector UnrealUp = ConvertLegacyShipLocationToUE(LegacyCamera->vup());

    // Phase 9 (ship only): the legacy DropCam stand-off is based on Ship::Radius(),
    // which is not equivalent to the actual rendered Unreal hull dimensions.
    // Do not modify the legacy camera or ship; adjust only the passive view pose.
    Ship* DropShip = CamDir->GetShip();
    if (DropShip && DropShip->IsDropCam())
    {
        for (TActorIterator<AShipActor> It(World); It; ++It)
        {
            AShipActor* ShipView = *It;
            if (!IsValid(ShipView) || ShipView->GetRuntimeShip() != DropShip)
                continue;

            FVector HullCenter = ShipView->GetActorLocation();
            FVector HullExtent = FVector::ZeroVector;
            bool bHaveVisibleHull = false;

            // A ship may have a spawned Blueprint visual with its HullMesh hidden.
            if (IsValid(ShipView->VisualActor))
            {
                ShipView->VisualActor->GetActorBounds(false, HullCenter, HullExtent, true);
                bHaveVisibleHull = !HullExtent.IsNearlyZero();
            }
            if (!bHaveVisibleHull && IsValid(ShipView->HullMesh))
            {
                // UPrimitiveComponent::Bounds is the world-space box/sphere bound.
                // UStaticMeshComponent has no GetComponentBounds() member function.
                const FBoxSphereBounds ComponentBounds = ShipView->HullMesh->Bounds;
                HullCenter = ComponentBounds.Origin;
                HullExtent = ComponentBounds.BoxExtent;
                bHaveVisibleHull = !HullExtent.IsNearlyZero();
            }

            if (bHaveVisibleHull)
            {
                const double HullRadius = HullExtent.Size();
                const double MinimumDistance = HullRadius * 3.0;
                const FVector FromHull = UnrealPosition - HullCenter;
                const double CurrentDistance = FromHull.Size();
                if (MinimumDistance > UE_DOUBLE_SMALL_NUMBER && CurrentDistance < MinimumDistance)
                {
                    FVector Away = FromHull.GetSafeNormal();
                    if (Away.IsNearlyZero())
                        Away = -UnrealForward.GetSafeNormal();
                    if (Away.IsNearlyZero())
                        Away = FVector::BackwardVector;
                    UnrealPosition = HullCenter + Away * MinimumDistance;
                    UnrealForward = (HullCenter - UnrealPosition).GetSafeNormal();
                    // Keep the original up vector unless nearly parallel to view.
                    if (FMath::Abs(FVector::DotProduct(UnrealForward, UnrealUp.GetSafeNormal())) > 0.99)
                        UnrealUp = FVector::UpVector;

                    static int32 ShipClearanceLogCount = 0;
                    if (ShipClearanceLogCount++ < 30)
                    {
                        UE_LOG(LogSSWRuntime, Display,
                            TEXT("[Phase9ShipDropCam] Ship='%s' VisualRadius=%.1f DistanceBefore=%.1f DistanceAfter=%.1f"),
                            ANSI_TO_TCHAR(DropShip->GetName()), HullRadius, CurrentDistance, MinimumDistance);
                    }
                }
            }
            break;
        }
    }

    // Phase 9: a MODE_ORBIT camera may target a station/observatory through
    // CameraManager::SetViewObject(), rather than Ship::DropCam(). Preserve
    // the original orbit simulation, but prevent the Unreal view entering
    // a much larger imported visual hull.
    if (CamDir->GetMode() >= CameraManager::MODE_ORBIT)
    {
        Ship* OrbitTarget = CamDir->GetViewObject();
        // Phase 9 station target probe: emit once per change, including null targets.
        // A null ViewObject means the authored station camera was never bound;
        // moving the UE camera or multiplying the mesh cannot fix that case.
        static FString PreviousStationProbe;
        const FString StationProbe = OrbitTarget
            ? FString(ANSI_TO_TCHAR(OrbitTarget->GetName())) : FString(TEXT("<null>"));
        if (StationProbe != PreviousStationProbe)
        {
            UE_LOG(LogSSWRuntime, Display,
                TEXT("[Phase9StationTarget] Mode=%d ViewObject='%s' ViewOrbital=%d HasCameraShip=%d"),
                CamDir->GetMode(), *StationProbe,
                CamDir->GetViewOrbital() ? 1 : 0, CamDir->GetShip() ? 1 : 0);
            PreviousStationProbe = StationProbe;
        }
        const bool bNamedStationTarget = OrbitTarget &&
            (FString(ANSI_TO_TCHAR(OrbitTarget->GetName())).Contains(TEXT("Tal Vesta"), ESearchCase::IgnoreCase) ||
             FString(ANSI_TO_TCHAR(OrbitTarget->GetName())).Contains(TEXT("Trellis-Solus"), ESearchCase::IgnoreCase));
        if (OrbitTarget && (CamDir->GetMode() == CameraManager::MODE_ORBIT || bNamedStationTarget))
        {
            for (TActorIterator<AShipActor> It(World); It; ++It)
            {
                AShipActor* ShipView = *It;
                if (!IsValid(ShipView) || ShipView->GetRuntimeShip() != OrbitTarget)
                    continue;

                FVector HullCenter = ShipView->GetActorLocation();
                FVector HullExtent = FVector::ZeroVector;
                bool bHaveHull = false;
                if (IsValid(ShipView->VisualActor))
                {
                    ShipView->VisualActor->GetActorBounds(false, HullCenter, HullExtent, true);
                    bHaveHull = !HullExtent.IsNearlyZero();
                }
                if (!bHaveHull && IsValid(ShipView->HullMesh))
                {
                    const FBoxSphereBounds& Bounds = ShipView->HullMesh->Bounds;
                    HullCenter = Bounds.Origin;
                    HullExtent = Bounds.BoxExtent;
                    bHaveHull = !HullExtent.IsNearlyZero();
                }

                if (bHaveHull)
                {
                    const double MinimumDistance = HullExtent.Size() * 3.0;
                    const FVector Offset = UnrealPosition - HullCenter;
                    const double ActualDistance = Offset.Size();
                    // Only these two authored station shots need upper-bound
                    // framing. Preserve every ship and other orbit sequence.
                    const FString OrbitName = ANSI_TO_TCHAR(OrbitTarget->GetName());
                    const bool bStationFraming =
                        OrbitName.Contains(TEXT("Tal Vesta"), ESearchCase::IgnoreCase) ||
                        OrbitName.Contains(TEXT("Trellis-Solus"), ESearchCase::IgnoreCase);
                    const double MaximumDistance = HullExtent.Size() * 8.0;
                    if ((ActualDistance < MinimumDistance ||
                         (bStationFraming && ActualDistance > MaximumDistance)) &&
                        MinimumDistance > UE_DOUBLE_SMALL_NUMBER)
                    {
                        FVector Away = Offset.GetSafeNormal();
                        if (Away.IsNearlyZero())
                            Away = -UnrealForward.GetSafeNormal();
                        if (Away.IsNearlyZero())
                            Away = FVector::BackwardVector;
                        const double ClampedDistance = FMath::Clamp(ActualDistance,
                            MinimumDistance, bStationFraming ? MaximumDistance : FMath::Max(ActualDistance, MinimumDistance));
                        UnrealPosition = HullCenter + Away * ClampedDistance;
                        UnrealForward = (HullCenter - UnrealPosition).GetSafeNormal();
                        if (FMath::Abs(FVector::DotProduct(UnrealForward, UnrealUp.GetSafeNormal())) > 0.99)
                            UnrealUp = FVector::UpVector;
                        static int32 OrbitClearanceLogCount = 0;
                        if (OrbitClearanceLogCount++ < 30)
                            UE_LOG(LogSSWRuntime, Display,
                                TEXT("[Phase9StationOrbit] Target='%s' MeshRadius=%.1f Before=%.1f After=%.1f"),
                                ANSI_TO_TCHAR(OrbitTarget->GetName()), HullExtent.Size(),
                                ActualDistance, ClampedDistance);
                    }
                }
                break;
            }
        }
    }

    // Planet aim correction is applied by UpdateWorld after this pose is
    // synchronized and after UpdateMissionSpace has positioned body proxies.

    // Diagnostics use the *final* post-clearance UE pose, not the legacy
    // forward vector (which is invalid as an alignment test after correction).
    if (CamDir->GetMode() >= CameraManager::MODE_ORBIT)
    {
        Ship* Station = CamDir->GetViewObject();
        if (Station)
        {
            const FString Name = ANSI_TO_TCHAR(Station->GetName());
            if (Name.Contains(TEXT("Trellis-Solus"), ESearchCase::IgnoreCase) ||
                Name.Contains(TEXT("Tal Vesta"), ESearchCase::IgnoreCase))
            {
                static int32 StationFrameCounter = 0;
                if ((StationFrameCounter++ % 120) == 0)
                {
                    for (TActorIterator<AShipActor> It(World); It; ++It)
                    {
                        AShipActor* Actor = *It;
                        if (IsValid(Actor) && Actor->GetRuntimeShip() == Station)
                        {
                            const FVector ToTarget = (Actor->GetActorLocation() - UnrealPosition).GetSafeNormal();
                            UE_LOG(LogSSWRuntime, Display,
                                TEXT("[Phase9FinalStationCamera] Target='%s' Mode=%d Camera=%s Actor=%s FacingDot=%.5f Region=%p"),
                                *Name, CamDir->GetMode(), *UnrealPosition.ToString(),
                                *Actor->GetActorLocation().ToString(),
                                FVector::DotProduct(UnrealForward.GetSafeNormal(), ToTarget), CameraRegion);
                            break;
                        }
                    }
                }
            }
        }
    }

    if (IsValid(PassiveView))
        PassiveView->ApplyLegacyView(UnrealPosition, UnrealForward, UnrealRight, UnrealUp);
    else if (IsValid(CompatibilityView))
        CompatibilityView->ApplyLegacyView(UnrealPosition, UnrealForward, UnrealRight, UnrealUp);
}

void USSWRuntimeSubsystem::GameState()
{
    switch (GameMode)
    {
    case EGameMode::BOOT:
    case EGameMode::INIT:
        break;

    case EGameMode::MENU:
        HandleMenuState();
        break;

    case EGameMode::CLOD:
    case EGameMode::PREP:
    case EGameMode::LOAD:
        HandleLoadState();
        break;

    case EGameMode::PLAN:
        HandlePlanState();
        break;

    case EGameMode::CMPN:
        HandleCampaignState();
        break;

    case EGameMode::EXIT:
        HandleExitState();
        break;

    default:
        break;
    }

    if (MusicManager::GetInstance())
    {
        MusicManager::GetInstance()->ExecFrame();
    }
}

void USSWRuntimeSubsystem::UpdateScreen()
{
}

void USSWRuntimeSubsystem::CollectStats()
{
}

void USSWRuntimeSubsystem::SetGameMode(EGameMode NewMode)
{
    if (GameMode == NewMode)
        return;

    const EGameMode OldMode = GameMode;

    UE_LOG(LogSSWRuntime, Log,
        TEXT("[RUNTIME] GameMode: %d -> %d"),
        static_cast<int32>(OldMode),
        static_cast<int32>(NewMode));

    switch (NewMode)
    {
    case EGameMode::BOOT:
    case EGameMode::INIT:
        SetPaused(true);
        break;

    case EGameMode::LOAD:
    case EGameMode::CLOD:
    case EGameMode::PREP:
        SetPaused(true);
        break;

    case EGameMode::PLAY:
        if (!SimInstance)
        {
            CreateWorld();
        }

        SetTimeCompression(1);
        SetPaused(false);
        break;

    case EGameMode::MENU:
        SetPaused(true);

        if (OldMode == EGameMode::PLAY)
        {
            if (SimInstance)
            {
                SimInstance->UnloadMission();
            }
        }
        break;

    case EGameMode::CMPN:
    case EGameMode::PLAN:
        SetPaused(true);
        break;

    default:
        SetPaused(true);
        break;
    }

    GameMode = NewMode;
}

EGameMode USSWRuntimeSubsystem::GetGameMode() const
{
    return GameMode;
}

void USSWRuntimeSubsystem::HandleMenuState()
{
    if (MusicManager::GetInstance() &&
        MusicManager::GetInstance()->GetMode() != MusicMode::CREDITS)
    {
        MusicManager::SetMode(MusicMode::MENU);
    }
}

void USSWRuntimeSubsystem::HandleLoadState()
{
    if (GameMode == EGameMode::CLOD)
    {
        MusicManager::SetMode(MusicMode::MENU);
    }
    else
    {
        MusicManager::SetMode(MusicMode::BRIEFING);
    }
}

void USSWRuntimeSubsystem::HandlePlanState()
{
    MusicManager::SetMode(MusicMode::BRIEFING);
}

void USSWRuntimeSubsystem::HandleCampaignState()
{
}

void USSWRuntimeSubsystem::HandleExitState()
{
    UE_LOG(LogSSWRuntime, Log, TEXT("[RUNTIME] EXIT state requested."));

    StopRuntime();

    if (UWorld* WorldContext = GetWorld())
    {
        UKismetSystemLibrary::QuitGame(
            WorldContext,
            nullptr,
            EQuitPreference::Quit,
            true
        );
    }
}

void USSWRuntimeSubsystem::MapKeys()
{
    const int32 NumKeys = KeyCfg.GetNumKeys();

    if (NumKeys <= 0)
    {
        UE_LOG(LogSSWRuntime, Warning,
            TEXT("[RUNTIME] No runtime key mappings available."));
        return;
    }

    MapKeys(&KeyCfg, NumKeys);

    if (RuntimeInput)
    {
        RuntimeInput->MapKeys(KeyCfg.GetMapping(), NumKeys);
    }

    UE_LOG(LogSSWRuntime, Log,
        TEXT("[RUNTIME] Applied runtime key mappings. NumKeys=%d"),
        NumKeys);
}

void USSWRuntimeSubsystem::MapKeys(KeyMap* Mapping, int32 NumKeys)
{
    if (!Mapping)
        return;

    for (int32 Index = 0; Index < NumKeys; ++Index)
    {
        KeyMapEntry* Entry = Mapping->GetKeyMap(Index);

        if (!Entry)
            continue;

        if (Entry->act >= KEY_MAP_FIRST && Entry->act <= KEY_MAP_LAST)
        {
            MapKey(Entry->act, Entry->key, Entry->alt);
        }
    }
}

void USSWRuntimeSubsystem::MapKey(int32 Action, int32 Key, int32 Alt)
{
    if (Action < 0 || Action >= 256)
        return;

    KeyMapArray[Action] = Key;
    KeyAltArray[Action] = Alt;

#if PLATFORM_WINDOWS
    GetAsyncKeyState(Key);
    GetAsyncKeyState(Alt);
#endif
}

void USSWRuntimeSubsystem::SetupSplash()
{
    UE_LOG(LogSSWRuntime, Log,
        TEXT("[RUNTIME] SetupSplash skipped - Unreal boot/menu flow owns splash."));
}

uint32 USSWRuntimeSubsystem::GetTimeCompression() const
{
    return TimeCompression;
}

bool USSWRuntimeSubsystem::HasTravelThreats(Ship* Pilot)
{
    SimRegion* Region = Pilot ? Pilot->GetRegion() : nullptr;
    if (!Region) return false;
    if (Pilot->GetThreatList().size()) return true;

    const int ObserverIFF = Pilot->GetIFF();
    const auto IsThreatIFF = [ObserverIFF](int IFF)
    {
        return IFF < 0 || (IFF > 0 && IFF != ObserverIFF);
    };

    // Contacts lists display opposing ships throughout the active region.
    ListIter<Ship> Ships = Region->GetShips();
    while (++Ships)
    {
        const Ship* Contact = Ships.value();
        if (Contact && Contact != Pilot && !Contact->IsDead() && !Contact->IsDying() &&
            IsThreatIFF(Contact->GetIFF())) return true;
    }

    // Radar can report indeterminate IFF even for a ship whose team is known to the simulation.
    ListIter<SimContact> Tracks = Pilot->GetContactList();
    while (++Tracks)
    {
        const SimContact* Track = Tracks.value();
        if (!Track) continue;
        const Ship* Contact = Track->GetShip();
        if (Contact && (Contact == Pilot || Contact->IsDead() || Contact->IsDying())) continue;
        if ((Contact || Track->GetShot()) && IsThreatIFF(Track->GetIFF(Pilot))) return true;
    }
    return false;
}

bool USSWRuntimeSubsystem::CanAccelerateTravel() const
{
    return false; // Persistent universe time is never accelerated by a pilot.
}

void USSWRuntimeSubsystem::SetTimeCompression(uint32 Comp)
{
    if (Comp != 1) return;
    if (Comp == TimeCompression) return;
    if (GameMode == EGameMode::PLAY && Comp > 1 &&
        ((Comp != 2 && Comp != 5 && Comp != 10 && Comp != 20) || !CanAccelerateTravel())) return;
    if (Comp > 0 && Comp <= 100)
    {
        UE_LOG(LogSSWRuntime, Log,
            TEXT("[RUNTIME] TimeCompression %u -> %u"),
            TimeCompression,
            Comp);

        TimeCompression = Comp;
        Game::SetSimulationStep(Game::FrameTime(), Comp);
        SyncExplosionClock();
        SyncBeamPresentationClock();
    }
}

void USSWRuntimeSubsystem::SetPaused(bool bInPaused)
{
    if (bPaused == bInPaused)
        return;

    bPaused = bInPaused;
    Game::SetPausedState(bPaused);
    if(auto* GI=GetGameInstance())if(auto* Timer=GI->GetSubsystem<UTimerSubsystem>()){
        if(bPaused)Timer->PauseMissionClock();else Timer->ResumeMissionClock();
    }
    SyncExplosionClock();
    SyncBeamPresentationClock();

    UE_LOG(LogSSWRuntime, Log,
        TEXT("[RUNTIME] Pause state: %s"),
        bPaused ? TEXT("PAUSED") : TEXT("RUNNING"));
}

bool USSWRuntimeSubsystem::IsPaused() const
{
    return bPaused;
}

void USSWRuntimeSubsystem::StartOrResumeGame()
{
    UE_LOG(LogSSWRuntime, Log, TEXT("[RUNTIME] StartOrResumeGame"));

    SetPaused(false);
    SetTimeCompression(1);
    SetGameMode(EGameMode::PLAY);
}

void USSWRuntimeSubsystem::GetPlayerCam(int32 Mode)
{
    if (!CamDir)
    {
        CamDir = CameraManager::GetInstance();
    }

    if (!CamDir)
    {
        UE_LOG(LogSSWRuntime, Warning,
            TEXT("[RUNTIME] PlayerCam failed. CameraManager is null."));
        return;
    }

    CamDir->SetMode(Mode);

    UE_LOG(LogSSWRuntime, Verbose,
        TEXT("[RUNTIME] PlayerCam Mode=%d"),
        Mode);
}

AShipActor*
USSWRuntimeSubsystem::SpawnVisualForRuntimeShip(Ship* RuntimeShip)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_SpawnShipVisual);
    if(IsRunningDedicatedServer() || (GetWorld() && GetWorld()->GetNetMode()==NM_DedicatedServer)) return nullptr;
    if (!RuntimeShip)
    {
        return nullptr;
    }

    // One managed visual per simulation object. Do not deduplicate by ship name:
    // distinct mission elements/regions can legitimately reuse a callsign.
    for (int32 Index = MissionPresentationShips.Num()-1; Index >= 0; --Index)
    {
        AShipActor* Existing = MissionPresentationShips[Index].Get();
        if (!Existing || Existing->IsActorBeingDestroyed())
        {
            MissionPresentationShips.RemoveAtSwap(Index);
            continue;
        }
        if (Existing->GetRuntimeShip() == RuntimeShip)
        {
            UE_LOG(LogSSWRuntime, Verbose, TEXT("[RuntimeVisual] Reusing actor '%s' for Ship=%p"),
                *Existing->GetName(), RuntimeShip);
            return Existing;
        }
    }

    UWorld* World =
        GetWorld();

    if (!World)
    {
        UE_LOG(LogSSWRuntime, VeryVerbose,
            TEXT("[RuntimeVisual] No World for Ship='%hs'"),
            RuntimeShip->GetName());

        return nullptr;
    }

    const ShipDesign* Design =
        RuntimeShip->Design();

    if (!Design)
    {
        UE_LOG(LogSSWRuntime, VeryVerbose,
            TEXT("[RuntimeVisual] No Design for Ship='%hs'"),
            RuntimeShip->GetName());

        return nullptr;
    }

    const FString DesignName =
        ANSI_TO_TCHAR(Design->name);

    const FShipDesign* Row =
        ShipDesignRegistry::Find(DesignName);

    if (!Row)
    {
        UE_LOG(LogSSWRuntime, VeryVerbose,
            TEXT("[RuntimeVisual] No FShipDesign row for Ship='%hs' Design='%s'"),
            RuntimeShip->GetName(),
            *DesignName);

        return nullptr;
    }

    const bool bGroundAirfield = RuntimeShip->IsGroundUnit() && GroundAirfield::UsesApron(FName(*DesignName));
    auto Mark=GroundAirfield::DefaultMark(FName(ANSI_TO_TCHAR(RuntimeShip->GetName())),FName(*DesignName));
    if (bGroundAirfield)
    {
        if (const auto* Unit=RuntimeShip->GetCombatUnit())
            if (const auto* Group=Unit->GetCombatGroup())
                switch (Group->GetEmpire())
                {
                case EEMPIRE_NAME::Marakan: Mark=GroundAirfield::EMark::Marakan; break;
                case EEMPIRE_NAME::Dantari: Mark=GroundAirfield::EMark::Dantari; break;
                case EEMPIRE_NAME::Terellian: Mark=GroundAirfield::EMark::Alliance; break;
                default: Mark=GroundAirfield::EMark::Civilian; break;
                }
    }
    UClass* BPClass = nullptr;
    if (bGroundAirfield)
        BPClass = ShipVisualCatalog::Resolve(TEXT("Airbase1"), TEXT("Base1"));
    else
    {
        BPClass = MissionShipPresentationClasses.FindRef(FName(*Row->ShipName));
        if (!BPClass) BPClass = ShipVisualCatalog::Resolve(DesignName, Row->Model);
    }
    if (!BPClass)
    {
        UE_LOG(LogSSWRuntime, Warning, TEXT("[RuntimeVisual] Missing ship Blueprint for Design='%s' Expected='%s'"),
            *DesignName, *ShipVisualCatalog::CanonicalClassPath(DesignName, Row->Model));
        return nullptr;
    }

    const FVector SpawnLoc =
        GetVisualSpawnLocationForRuntimeShip(
            RuntimeShip);

    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride =
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    RuntimeShipVisualLifetime::ConfigureSpawn(Params,*World);
    const double UnitsPerMeter = GetPresentationUnitsPerMeter(RuntimeShip->GetRegion());
    AShipActor* ShipActor = nullptr;
    for (int32 Index = PreparedFighterVisuals.Num() - 1; Index >= 0; --Index)
    {
        auto& Prepared = PreparedFighterVisuals[Index];
        AShipActor* Candidate = Prepared.Actor.Get();
        if (!Candidate)
        {
            PreparedFighterVisuals.RemoveAtSwap(Index);
            continue;
        }
        if (Prepared.Design != Design || Candidate->GetClass() != BPClass || Prepared.UnitsPerMeter != UnitsPerMeter)
            continue;

        TRACE_CPUPROFILER_EVENT_SCOPE(SSW_UseWarmFighter);
        Candidate->SetActorLocation(SpawnLoc, false, nullptr, ETeleportType::TeleportPhysics);
        for (const FSuspendedFighterActor& State : Prepared.SuspendedActors)
            if (AActor* Part = State.Actor.Get())
            {
                Part->SetActorEnableCollision(State.bCollision);
                Part->SetActorTickEnabled(State.bTicking);
                Part->SetActorHiddenInGame(State.bHidden);
                for (const auto& Component : State.TickingComponents)
                    if (UActorComponent* Ticking = Component.Get()) Ticking->SetComponentTickEnabled(true);
            }
        ShipActor = Candidate;
        PreparedFighterVisuals.RemoveAtSwap(Index);
        break;
    }
    if (!ShipActor)
        ShipActor = World->SpawnActor<AShipActor>(BPClass, SpawnLoc, FRotator::ZeroRotator, Params);

    if (!ShipActor)
    {
        UE_LOG(LogSSWRuntime, VeryVerbose,
            TEXT("[RuntimeVisual] Spawn failed Ship='%hs'"),
            RuntimeShip->GetName());

        return nullptr;
    }

#if WITH_EDITOR
    ShipActor->SetActorLabel(
        FString(
            ANSI_TO_TCHAR(
                RuntimeShip->GetName())));
#endif

    // Register even when no presentation builder exists, so the next
    // Begin/EndMissionPresentation can remove pre-mission visual proxies.
    MissionPresentationShips.AddUnique(ShipActor);
    // Use the authored hull scale in place of the actor or Blueprint default.
    // The presentation conversion below only maps simulation metres to UE units.
    if (FMath::IsFinite(Row->Scale) && Row->Scale > 0.0)
        ShipActor->SetActorScale3D(FVector(Row->Scale));
    ShipActor->SetPresentationUnitsPerMeter(UnitsPerMeter);
    // Bind measures navigation/collision bounds in simulation metres.
    ShipActor->BindRuntimeShip(RuntimeShip);
    auto* Janek = bGroundAirfield ? Cast<AJanekStationShipActor>(ShipActor) : nullptr;
    if (bGroundAirfield && ShipActor->HullMesh && (!Janek || !Janek->InstallGroundAirbase(Mark,FName(ANSI_TO_TCHAR(RuntimeShip->GetName())))))
    {
        if (UStaticMesh* Runway = LoadObject<UStaticMesh>(nullptr,
            TEXT("/Game/Assets/Ground/Airbases/Base1.Base1")))
        {
            ShipActor->SetHullMesh(Runway);
            // Base1 imports as (right, -forward, up). The flight deck uses
            // (forward, right, up) in actor space, a positive quarter-turn.
            ShipActor->HullMesh->SetWorldLocationAndRotation(
                ShipActor->GetActorLocation(),
                ShipActor->GetActorQuat() * FQuat(FVector::UpVector, HALF_PI));
            UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr,
                TEXT("/Game/Assets/Ground/Airbases/M_JanekRunway_PBR.M_JanekRunway_PBR"));
            if (!Material) Material = LoadObject<UMaterialInterface>(nullptr,
                TEXT("/Game/Assets/Ground/Airbases/M_Airbase_PBR.M_Airbase_PBR"));
            if (Material)
            {
                for (int32 Slot = 0; Slot < Runway->GetStaticMaterials().Num(); ++Slot)
                    ShipActor->HullMesh->SetMaterial(Slot, Material);
            }
        }
    }

    // Runtime positions already include the region transform. Parenting to a
    // presentation region would apply its transform a second time between updates.
    ShipActor->UpdateFromRuntimeShip(0.0f);
    if (Sim* Simulation = Sim::GetSim())
        ShipActor->RefreshRuntimePresentationRegion(Simulation->GetActiveRegion(), Simulation->GetPlayerShip());

    UE_LOG(LogSSWRuntime, VeryVerbose,
        TEXT("[RuntimeVisual] Spawned Ship='%hs' Actor='%s' Model='%s' Loc=%s"),
        RuntimeShip->GetName(),
        *ShipActor->GetName(),
        *ShipVisualCatalog::DefinitionName(DesignName, Row->Model),
        *SpawnLoc.ToString());

    return ShipActor;
}

FVector
USSWRuntimeSubsystem::ConvertLegacyShipLocationToUE(
    const FVector& LegacyLoc) const
{
    return SSWWorldPresentation::ToUnrealAxes(LegacyLoc);
}

AActor*
USSWRuntimeSubsystem::FindRegionActorForRuntimeShip(
    Ship* RuntimeShip) const
{
    if (!RuntimeShip ||
        !RuntimeShip->GetRegion())
    {
        return nullptr;
    }

    UWorld* World =
        GetWorld();

    if (!World)
    {
        return nullptr;
    }

    const FString RegionName =
        FString(
            ANSI_TO_TCHAR(
                RuntimeShip->GetRegion()->GetName()))
        .TrimStartAndEnd();

    if (RegionName.IsEmpty())
    {
        return nullptr;
    }

    const FString RegionActorNameA =
        RegionName + TEXT("_REGION");

    for (TActorIterator<AActor> It(World); It; ++It)
    {
        AActor* Candidate =
            *It;

        if (!IsValid(Candidate))
        {
            continue;
        }

        const FString ActorName =
            Candidate->GetName();

        const FString ActorLabel =
#if WITH_EDITOR
            Candidate->GetActorLabel();
#else
            ActorName;
#endif

        if (ActorName.Equals(RegionActorNameA, ESearchCase::IgnoreCase) ||
            ActorLabel.Equals(RegionActorNameA, ESearchCase::IgnoreCase) ||
            (ActorName.Contains(RegionName, ESearchCase::IgnoreCase) &&
            ActorName.Contains(TEXT("REGION"), ESearchCase::IgnoreCase)) ||
            (ActorLabel.Contains(RegionName, ESearchCase::IgnoreCase) &&
            ActorLabel.Contains(TEXT("REGION"), ESearchCase::IgnoreCase)))
        {
            UE_LOG(LogSSWRuntime, VeryVerbose,
                TEXT("[RuntimeVisual] RegionActor Ship='%hs' Region='%s' Actor='%s' Label='%s'"),
                RuntimeShip->GetName(),
                *RegionName,
                *ActorName,
                *ActorLabel);

            return Candidate;
        }
    }

    UE_LOG(LogSSWRuntime, VeryVerbose,
        TEXT("[RuntimeVisual] No RegionActor found Ship='%hs' Region='%s'"),
        RuntimeShip->GetName(),
        *RegionName);

    return nullptr;
}

FVector
USSWRuntimeSubsystem::GetRegionVisualLocationForRuntimeShip(
    Ship* RuntimeShip) const
{
    return RuntimeShip ? GetVisualLocationForRegion(RuntimeShip->GetRegion(), RuntimeShip->GetLocation()) : FVector::ZeroVector;
}



void USSWRuntimeSubsystem::RefreshShipPresentationRegion()
{
    Sim* Simulation = Sim::GetSim();
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    if (PresentedShipRegion == Region && PresentedPilot == Pilot)
        return;

    PresentedShipRegion = Region;
    PresentedPilot = Pilot;
    for (const TWeakObjectPtr<AShipActor>& Entry : MissionPresentationShips)
        if (AShipActor* ShipActor = Entry.Get())
            ShipActor->RefreshRuntimePresentationRegion(Region, Pilot);
}

void USSWRuntimeSubsystem::PreloadMissionWeaponPresentation(Mission& Scenario)
{
    if (GUsingNullRHI || GetWorld()->GetNetMode() == NM_DedicatedServer)
        return;

    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_PreloadMissionWeaponPresentation);
    if (UClass* MuzzleClass = AMuzzleFlashExplosionActor::MuzzleClass().Get())
        MissionWeaponPresentationAssets.Add(MuzzleClass);
    // Keep the classes resident until EndMissionPresentation. ShipKiller can
    // request these during the first destruction, well after weapon pool setup.
    TSet<EExplosionType> Effects{EExplosionType::SHIELD_FLASH, EExplosionType::HULL_FLASH,
        EExplosionType::BEAM_FLASH, EExplosionType::SHOT_BLAST, EExplosionType::HULL_BURST,
        EExplosionType::LARGE_EXPLOSION, EExplosionType::LARGE_BURST};
    TSet<FName> Fragments;
    TSet<FString> Requested;
    TSet<const FWeaponDesign*> Weapons;
    const auto AddWeapon = [&Requested, &Weapons](const FString& Name)
    {
        const FWeaponDesign* Design = WeaponDesignRegistry::Find(Name);
        if (!Design || Weapons.Contains(Design))
            return;
        Weapons.Add(Design);
        Requested.Add(WeaponBlueprintResolver::ProjectileClassPath(Design->Projectile));
        if (Design->bPrimary)
        {
            Requested.Add(Design->bBeam ? ABeamWeaponActor::BlueprintPathForWeapon(Design->Name)
                : ABoltWeaponActor::BlueprintPathForWeapon(Design->Name));
        }
        else
        {
            for (const FString& Source : {Design->Model, Design->Name})
            {
                const FString Key = FPaths::GetBaseFilename(Source);
                if (!Key.IsEmpty() && !Key.Contains(TEXT(" ")))
                    Requested.Add(FString::Printf(TEXT("/Game/Models/Weapons/%s/BP_%s.BP_%s_C"), *Key, *Key, *Key));
            }
            if (Design->Model.StartsWith(TEXT("/Game/")))
                Requested.Add(Design->Model);
        }
    };

    TSet<const FShipDesign*> SeenShips;
    for (ListIter<MissionElement> Element = Scenario.GetElements(); ++Element;)
    {
        const FShipDesign* Design = Element->GetShipDesign();
        if (!Design || SeenShips.Contains(Design))
            continue;
        SeenShips.Add(Design);
        if (const ShipDesign* Runtime = ShipDesignRegistry::FindLegacy(Design->ShipName))
        {
            for (const auto& Blast : Runtime->explosion)
                if (Blast.GetType()!=EExplosionType::NONE) Effects.Add(Blast.GetType());
            for (const auto& Piece : Runtime->debris)
            {
                if (Piece.GetCount()<=0) continue;
                if (!Piece.VisualModel.IsNone()) Fragments.Add(Piece.VisualModel);
                if (Piece.GetFireType()>0) Effects.Add(static_cast<EExplosionType>(Piece.GetFireType()));
            }
        }
        // Reserve the authored squadron's Blueprint for later launches. Holding
        // the class also keeps its Blueprint and hard asset references resident.
        if (Element->IsSquadron() && !Design->ShipName.IsEmpty())
        {
            if (UClass* ShipClass = ShipVisualCatalog::Resolve(Design->ShipName, Design->Model))
                MissionShipPresentationClasses.Add(FName(*Design->ShipName), ShipClass);
        }
        for (const FShipWeapon& Mount : Design->Weapon)
            AddWeapon(Mount.WeaponType);
        for (const FShipHardPoint& Hardpoint : Design->Hardpoint)
        {
            AddWeapon(Hardpoint.DesignName);
            for (const FString& Allowed : Hardpoint.AllowedWeaponTypes)
                AddWeapon(Allowed);
        }
    }

    for (const FString& Path : Requested)
    {
        if (!Path.IsEmpty() && FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(Path)))
            if (UObject* Asset = LoadObject<UObject>(nullptr, *Path))
                MissionWeaponPresentationAssets.Add(Asset);
    }

    // Thruster variants can first activate mid-fight, including after a retarget.
    // Retain all four since drive colours can differ from the owning empire.
    for (const TCHAR* Variant : {TEXT("Blue"), TEXT("Green"), TEXT("OrangeYellow"), TEXT("Red")})
    {
        const FString Path=FString::Printf(TEXT("/Game/Effects/Engines/NS_SSW_Nozzle_%s.NS_SSW_Nozzle_%s"),Variant,Variant);
        if (auto* Nozzle=LoadObject<UNiagaraSystem>(nullptr,*Path))
        {
            Nozzle->EnsureFullyLoaded();
            MissionWeaponPresentationAssets.Add(Nozzle);
        }
    }
    for (FName Model : Fragments)
        if (UClass* Fragment = ADebrisActor::ResolveVisualClass(Model).Get())
            MissionWeaponPresentationAssets.Add(Fragment);
    for (EExplosionType Type : Effects)
        if (UClass* Effect = AExplosionActor::VisualClass(Type).Get())
        {
            MissionWeaponPresentationAssets.Add(Effect);
            if (UNiagaraSystem* FX = Effect->GetDefaultObject<AExplosionActor>()->NiagaraSystem.Get())
            {
                FX->EnsureFullyLoaded();
                MissionWeaponPresentationAssets.AddUnique(FX);
            }
        }
#if WITH_EDITOR
    // Queue all loads before waiting. Cooked clients already have compiled scripts.
    for (UObject* Asset : MissionWeaponPresentationAssets)
        if (auto* FX=Cast<UNiagaraSystem>(Asset))
            FX->WaitForCompilationComplete(false, false);
#endif
    UE_LOG(LogTemp,Display,TEXT("[MissionFX] Preloaded %d effect types and %d debris models before flight"),
        Effects.Num(),Fragments.Num());
    if (auto* Pool = GetWorld()->GetSubsystem<UBoltVisualPoolSubsystem>())
    {
        TSet<UClass*> Classes;
        for (UObject* Asset : MissionWeaponPresentationAssets)
            if (UClass* Class = Cast<UClass>(Asset); UBoltVisualPoolSubsystem::Supports(Class))
                Classes.Add(Class);
        for (const FWeaponDesign* Design : Weapons)
        {
            if (Design->bPrimary)
                Classes.Add(Design->bBeam ? ABeamWeaponActor::BlueprintClassForWeapon(Design->Name).Get()
                    : ABoltWeaponActor::BlueprintClassForWeapon(Design->Name).Get());
        }
        for (UClass* Class : Classes)
        {
            if (!UBoltVisualPoolSubsystem::Supports(Class))
                continue;
            const int32 Count = Class->IsChildOf(ABoltWeaponActor::StaticClass()) ? 8 :
                Class->IsChildOf(AMuzzleFlashExplosionActor::StaticClass()) ? 24 :
                Class->IsChildOf(AExplosionActor::StaticClass()) ? 8 :
                Class->IsChildOf(ABeamWeaponActor::StaticClass()) ? 2 : 4;
            Pool->Prime(Class, Count);
        }
    }
}

void USSWRuntimeSubsystem::QueueFighterVisualWarmup(Mission& Scenario)
{
    if (!GetWorld() || GetWorld()->GetNetMode() != NM_Standalone || GUsingNullRHI ||
        !SimInstance || !SimInstance->GetActiveRegion())
        return;

    constexpr int32 ReservePerDesign = 4;
    constexpr int32 MaximumReserve = 24;
    TMap<const ShipDesign*, int32> Queued;
    for (ListIter<MissionElement> Element = Scenario.GetElements(); ++Element;)
    {
        if (FighterVisualRequests.Num() >= MaximumReserve) break;
        const FShipDesign* Row = Element->GetShipDesign();
        if (!Row || Element->Count() <= 0 || !Element->IsSquadron() || !Element->IsDropship()) continue;
        const FName Key(*Row->ShipName);
        UClass* Class = MissionShipPresentationClasses.FindRef(Key);
        if (!Class)
        {
            Class = ShipVisualCatalog::Resolve(Row->ShipName, Row->Model);
            if (Class) MissionShipPresentationClasses.Add(Key, Class);
        }
        // The Zodiac initializes its walkable cabin when bound to a live ship.
        if (!Class || !Class->IsChildOf(AFighterActor::StaticClass()) || Class->IsChildOf(AZodiacShipActor::StaticClass()))
            continue;
        const ShipDesign* Design = ShipDesignRegistry::FindLegacy(Key);
        if (!Design) continue;
        int32& Count = Queued.FindOrAdd(Design);
        const int32 ToQueue = FMath::Min3(Element->Count(), ReservePerDesign - Count, MaximumReserve - FighterVisualRequests.Num());
        for (int32 Index = 0; Index < ToQueue; ++Index)
            FighterVisualRequests.Add({Design, Key, Row->Scale});
        Count += ToQueue;
    }
}

TOptional<float> USSWRuntimeSubsystem::GetFighterVisualWarmupProgress() const
{
    if (FighterVisualRequestsCompleted >= FighterVisualRequests.Num() || !SimInstance || !SimInstance->GetActiveRegion())
        return {};
    return float(FighterVisualRequestsCompleted) / FighterVisualRequests.Num();
}

void USSWRuntimeSubsystem::AdvanceFighterVisualWarmup()
{
    if (FighterVisualRequestsCompleted >= FighterVisualRequests.Num() || !GetWorld() ||
        !SimInstance || !SimInstance->GetActiveRegion())
        return;

    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_WarmFighter);
    const FFighterVisualRequest& Request = FighterVisualRequests[FighterVisualRequestsCompleted++];
    const double UnitsPerMeter = GetPresentationUnitsPerMeter(SimInstance->GetActiveRegion());
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    RuntimeShipVisualLifetime::ConfigureSpawn(Params, *GetWorld());
    if (UClass* Class = MissionShipPresentationClasses.FindRef(Request.ClassKey))
        if (AShipActor* Actor = GetWorld()->SpawnActor<AShipActor>(Class, FVector::ZeroVector, FRotator::ZeroRotator, Params))
        {
            if (FMath::IsFinite(Request.HullScale) && Request.HullScale > 0.f)
                Actor->SetActorScale3D(FVector(Request.HullScale));
            Actor->SetPresentationUnitsPerMeter(UnitsPerMeter);
            Actor->PrepareLaunchVisual(*Request.Design);

            auto& Prepared = PreparedFighterVisuals.AddDefaulted_GetRef();
            Prepared.Actor = Actor;
            Prepared.Design = Request.Design;
            Prepared.UnitsPerMeter = UnitsPerMeter;
            TArray<AActor*> Parts{Actor};
            Actor->GetAttachedActors(Parts, false, true);
            for (AActor* Part : Parts)
                if (IsValid(Part))
                {
                    auto& State = Prepared.SuspendedActors.AddDefaulted_GetRef();
                    State.Actor = Part;
                    State.bHidden = Part->IsHidden();
                    State.bCollision = Part->GetActorEnableCollision();
                    State.bTicking = Part->IsActorTickEnabled();
                    Part->SetActorHiddenInGame(true);
                    Part->SetActorEnableCollision(false);
                    Part->SetActorTickEnabled(false);
                    for (UActorComponent* Component : TInlineComponentArray<UActorComponent*>(Part))
                        if (Component && Component->IsComponentTickEnabled())
                        {
                            State.TickingComponents.Add(Component);
                            Component->SetComponentTickEnabled(false);
                        }
                }
        }
}

void USSWRuntimeSubsystem::BeginMissionPresentation(ASystemSceneBuilder* Builder, Mission* Scenario)
{
    EndMissionPresentation();
    MissionPresentationBuilder = Builder;
    if (Builder && Scenario)
        PreloadMissionWeaponPresentation(*Scenario);
    if (Builder && Sim::GetSim() && Sim::GetSim()->GetActiveRegion())
    {
        Ship* PlayerShip = Sim::GetSim()->GetPlayerShip();
        Builder->UpdateMissionSpace(Sim::GetSim()->GetActiveRegion()->GetLocation(),
            PlayerShip ? ConvertLegacyShipLocationToUE(PlayerShip->GetLocation()) : FVector::ZeroVector,
            nullptr, FVector::ZeroVector, IsJanekSurface(Sim::GetSim()->GetActiveRegion()),
            UsesNativeGroundView(Sim::GetSim()->GetActiveRegion()));
    }
}
void USSWRuntimeSubsystem::RefreshTravelPresentation(ASystemSceneBuilder* Builder, bool bSnapShipPose)
{
    if (Builder && Builder != MissionPresentationBuilder.Get())
    {
        if (ASystemSceneBuilder* Previous = MissionPresentationBuilder.Get()) Previous->EndMissionSpace();
        MissionPresentationBuilder = Builder;
    }
    if (auto* Surface = NativeTerrain.Get()) Surface->Destroy();
    NativeTerrain.Reset();
    ClearProjectileVisuals();
    ClearMissionWaypoints();
    Sim* Simulation = Sim::GetSim();
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    if (!Region) return;
    for (const TWeakObjectPtr<AShipActor>& Actor : MissionPresentationShips)
        if (Actor.IsValid() && Actor->GetRuntimeShip()) Actor->SetActorHiddenInGame(Actor->GetRuntimeShip()->GetRegion() != Region);
    for (int Index=0; Index<Region->GetShips().size(); ++Index)
        if (Ship* Data = Region->GetShips()[Index])
            if (!Data->IsDead() && !Data->IsDying())
                if (AShipActor* Visual = SpawnVisualForRuntimeShip(Data))
                {
                    Visual->SetActorHiddenInGame(false);
                    if (bSnapShipPose) Visual->UpdateFromRuntimeShip(0.0f);
                }
    if (ASystemSceneBuilder* Current = MissionPresentationBuilder.Get())
        Current->UpdateMissionSpace(Region->GetLocation(),
            Simulation->GetPlayerShip() ? ConvertLegacyShipLocationToUE(Simulation->GetPlayerShip()->GetLocation()) : FVector::ZeroVector,
            nullptr, FVector::ZeroVector, IsJanekSurface(Region), UsesNativeGroundView(Region));
    UpdateMissionWaypoints();
}

void USSWRuntimeSubsystem::HandleMissionUnloading()
{
    SetPaused(true);
    SetTimeCompression(1);
    if (UGameInstance* GI = GetGameInstance())
        if (UTimerSubsystem* Timer = GI->GetSubsystem<UTimerSubsystem>()) Timer->StopMissionRun();
    EndMissionPresentation();
}

void USSWRuntimeSubsystem::EndMissionPresentation()
{
    SelectedJumpRoute.Reset();
    MissionWeaponPresentationAssets.Reset();
    MissionShipPresentationClasses.Reset();
    FighterVisualRequests.Reset();
    FighterVisualRequestsCompleted = 0;
    for (const FPreparedFighterVisual& Prepared : PreparedFighterVisuals)
        if (AShipActor* Actor = Prepared.Actor.Get()) Actor->Destroy();
    PreparedFighterVisuals.Reset();
    if(auto* Surface=NativeTerrain.Get())Surface->Destroy();NativeTerrain.Reset();
    ClearMissionWaypoints();
    ClearProjectileVisuals();
    ClearExplosionVisuals();
    for (const TWeakObjectPtr<AShipActor>& Actor : MissionPresentationShips)
    {
        if (!Actor.IsValid()) continue;
        Actor->SetActorTickEnabled(false);
        Actor->BindRuntimeShip(nullptr);
        Actor->Destroy();
    }
    MissionPresentationShips.Empty();
    PresentedShipRegion = nullptr;
    PresentedPilot = nullptr;
    MissionPresentationOffsets.Empty();
    MissionPresentationRadii.Empty();
    if (ASystemSceneBuilder* Builder = MissionPresentationBuilder.Get())
        { Builder->EndMissionSpace(); Builder->ResetTemporaryCutsceneBodyScales(); }
    MissionPresentationBuilder.Reset();
}

// Deck positions must share the carrier's visual frame: region-shell offsets,
// per-group depth and overlap spacing are not valid inside a hangar.
bool USSWRuntimeSubsystem::GetCarrierVisualPoint(const Ship* Carrier, const FVector& SimPoint, FVector& OutPoint) const
{
    if (!Carrier || !Carrier->GetRegion()) return false;
    for(const TWeakObjectPtr<AShipActor>& Visual:MissionPresentationShips)
        if(Visual.IsValid() && Visual->GetRuntimeShip()==Carrier)
        {
            const FVector Delta=SimPoint-Carrier->GetLocation();
            const Camera& Frame=Carrier->GetCam();
            const FVector Local(FVector::DotProduct(Delta,Frame.vpn()),
                FVector::DotProduct(Delta,Frame.vrt()),FVector::DotProduct(Delta,Frame.vup()));
            // FlightDeck::Orient already applies authored hull scale in metres.
            // Apply only the presentation units here, not the actor's asset scale.
            OutPoint=Visual->GetActorTransform().TransformPositionNoScale(Local * Visual->GetPresentationUnitsPerMeter());
            return true;
        }
    OutPoint = GetVisualLocationForRegion(Carrier->GetRegion(), SimPoint);
    return true;
}

FVector USSWRuntimeSubsystem::GetVisualSpawnLocationForRuntimeShip(Ship* RuntimeShip) const
{
    if (RuntimeShip && RuntimeShip->GetFlightPhase() == EOPSMode::DOCKING)
        if (const FlightDeck* Deck = RuntimeShip->GetDock(); Deck && Deck->IsRecoveryTransferring(RuntimeShip))
            if (const Ship* Carrier = Deck->GetCarrier())
                if (auto* Visual = Cast<ACarrierActor>(Carrier->GetNativePresentation()))
                    return Visual->ConvertDeckFighterToUE(RuntimeShip);
    const FVector LaunchPosition = GetRegionVisualLocationForRuntimeShip(RuntimeShip);
    if (RuntimeShip && RuntimeShip->GetCarrier())
        if (const auto* Visual = Cast<ACarrierActor>(RuntimeShip->GetCarrier()->GetNativePresentation()))
        {
            FVector Start;
            if (Visual->ResolveStagedFighterPosition(*RuntimeShip, LaunchPosition, Start))
                return Start;
        }
    return LaunchPosition;
}

void USSWRuntimeSubsystem::ClearProjectileVisuals()
{
    for(auto& Entry:AsteroidVisuals)if(auto* Actor=Entry.Value.Get())Actor->Destroy();
    AsteroidVisuals.Reset();
    AsteroidVariantMeshes.Reset();
    if (auto* Marker = AsteroidFieldContact.Get()) Marker->Destroy();
    AsteroidFieldContact.Reset();
    for (auto& Entry : DebrisVisuals)
        if (auto* Actor = Entry.Value.Get()) Actor->Destroy();
    DebrisVisuals.Reset();
    auto* Pool=GetWorld()?GetWorld()->GetSubsystem<UBoltVisualPoolSubsystem>():nullptr;
    for(auto& Pair:ProjectileVisuals)if(auto* Actor=Pair.Value.Get())
    {
        if(Pool) Pool->Release(Actor);
        else Actor->Destroy();
    }
    ReleasePoses.Reset();
    ProjectileVisuals.Empty(); ProjectileMeshes.Empty(); ProjectileFallbackMesh=nullptr;
}
void USSWRuntimeSubsystem::UpdateDebrisVisuals()
{
    UWorld* World = GetWorld();
    SimRegion* Region = SimInstance ? SimInstance->GetActiveRegion() : nullptr;
    TSet<Debris*> Alive;
    if (World && Region)
    {
        for (int32 Index = 0; Index < Region->GetRocks().size(); ++Index)
        {
            Debris* Piece = Region->GetRocks()[Index];
            if (!Piece || Piece->GetVisualModel().IsNone() || Piece->GetLife() <= 0) continue;
            Alive.Add(Piece);
            ADebrisActor* Actor = DebrisVisuals.FindRef(Piece).Get();
            if (!Actor || Actor->GetVisualModel() != Piece->GetVisualModel())
            {
                if (Actor) Actor->Destroy();
                const auto Class = ADebrisActor::ResolveVisualClass(Piece->GetVisualModel());
                if (!Class) continue;
                FActorSpawnParameters Params;
                Params.ObjectFlags |= RF_Transient;
                Actor = World->SpawnActor<ADebrisActor>(Class, FTransform::Identity, Params);
                if (!Actor) continue;
                Actor->SetVisualModel(Piece->GetVisualModel());
                DebrisVisuals.Add(Piece, Actor);
            }
            Actor->UpdateFromSimulation(*Piece, GetVisualLocationForRegion(Region, Piece->GetLocation()), GetPresentationUnitsPerMeter(Region));
        }
    }

    for (auto It = DebrisVisuals.CreateIterator(); It; ++It)
    {
        if (Alive.Contains(It.Key())) continue;
        if (auto* Actor = It.Value().Get()) Actor->Destroy();
        It.RemoveCurrent();
    }
}

void USSWRuntimeSubsystem::UpdateAsteroidVisuals()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_AsteroidVisuals);
    UWorld* World=GetWorld();SimRegion* Region=SimInstance?SimInstance->GetActiveRegion():nullptr;
    if (World && Region && Region->GetTrainingAsteroidField().IsSet())
    {
        const FVector Center = Region->GetTrainingAsteroidField().GetValue();
        const FVector Position = GetVisualLocationForRegion(Region, Center);
        if (!AsteroidFieldContact.IsValid())
        {
            FActorSpawnParameters Params;
            Params.ObjectFlags |= RF_Transient;
            if (auto* Marker = World->SpawnActor<AWaypointActor>(Position, FRotator::ZeroRotator, Params))
            {
                Marker->Tags.AddUnique(TEXT("MissionNavigationTarget"));
                Marker->SectorName = ANSI_TO_TCHAR(Region->GetName());
                Marker->Description = TEXT("Janek Asteroid Field");
                Marker->NamedLocationType = TEXT("Asteroid Field");
                Marker->bAsteroidFieldContact = true;
                Marker->LegacyLocation = OtherHand(Center);
                Marker->SetActorScale3D(FVector(GetPresentationUnitsPerMeter(Region)));
                Marker->RefreshAppearance(false);
                Marker->SetActorTickEnabled(false);
                AsteroidFieldContact = Marker;
            }
        }
        else
            AsteroidFieldContact->SetActorLocation(Position);
    }
    else if (auto* Marker = AsteroidFieldContact.Get())
    {
        Marker->Destroy();
        AsteroidFieldContact.Reset();
    }

    TSet<Asteroid*> Alive;
    const auto* Library=GetDefault<UAsteroidLibrarySettings>();
    if(World && Region && Library->Meshes.Num()>0)for(int I=0;I<Region->GetRoids().size();++I){
        Asteroid* Rock=Region->GetRoids()[I];if(!Rock)continue;Alive.Add(Rock);
        auto* Actor=Cast<ANativeAsteroidActor>(AsteroidVisuals.FindRef(Rock).Get());
        if(!Actor){FActorSpawnParameters Params;Params.ObjectFlags|=RF_Transient;
            Actor=World->SpawnActor<ANativeAsteroidActor>(FVector::ZeroVector,FRotator::ZeroRotator,Params);
            if(Actor)AsteroidVisuals.Add(Rock,Actor);}
        if (Actor) {
            const int32 Variant = Rock->GetMeshVariant() % Library->Meshes.Num();
            TObjectPtr<UStaticMesh>* Cached = AsteroidVariantMeshes.Find(Variant);
            UStaticMesh* Mesh = Cached ? Cached->Get() : Library->Meshes[Variant].LoadSynchronous();
            if (!Cached) AsteroidVariantMeshes.Add(Variant, Mesh);
            Actor->SetContactIdentity(Region, Rock->GetContactId());
            Actor->UpdateFromSimulation(*Rock, GetVisualLocationForRegion(Region, Rock->GetLocation()), Mesh, GetPresentationUnitsPerMeter(Region));
        }
    }
    for(auto It=AsteroidVisuals.CreateIterator();It;++It)if(!Alive.Contains(It.Key())){
        if(auto* A=It.Value().Get())A->Destroy();It.RemoveCurrent();}
}

void USSWRuntimeSubsystem::PresentCutsceneCombatFrame(const Sim& CutsceneSim, double Seconds)
{
    if (SimInstance != &CutsceneSim)
        return;

    // A scene can own the simulation clock while the menu runtime is paused.
    // Advance its camera using the same step as the scene's ships and effects.
    if (CamDir)
        CamDir->ExecFrame(Seconds);
    UpdateCombatVisuals(Seconds, false);
    SyncLegacyCameraView();
}

void USSWRuntimeSubsystem::ClearCutsceneCombat(const Sim& CutsceneSim)
{
    if (SimInstance != &CutsceneSim) return;
    if (auto* Cabin = CinematicZodiac.Get()) Cabin->SetCinematicFlightDeck(false);
    CinematicZodiac.Reset();
    ClearProjectileVisuals();
    ClearExplosionVisuals();
    for (auto& Entry : DebrisVisuals)
        if (ADebrisActor* Actor = Entry.Value.Get()) Actor->Destroy();
    DebrisVisuals.Reset();
}

void USSWRuntimeSubsystem::UpdateCombatVisuals(double Seconds, bool bPresentationPaused)
{
    UpdateDebrisVisuals();
    UpdateProjectileVisuals(Seconds, bPresentationPaused);
    UpdateExplosionVisuals(Seconds, bPresentationPaused);
}

void USSWRuntimeSubsystem::UpdateProjectileVisuals(double Seconds, bool bPresentationPaused)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_ProjectileVisuals);
    UWorld* World=GetWorld();
    SimRegion* Region=SimInstance?SimInstance->GetActiveRegion():nullptr;
    if(!World || !Region || !MissionPresentationBuilder.IsValid()){ClearProjectileVisuals();return;}
    auto* Pool = World->GetSubsystem<UBoltVisualPoolSubsystem>();
    TSet<SimShot*> Alive;
    const double UnitsPerMeter = GetPresentationUnitsPerMeter(Region);
    const auto Shots=ProjectilePresentationList::Collect(*Region);
    for(SimShot* Shot:Shots){
        if(!Shot || Shot->GetLife()<=0)continue;
        // Legacy recon emits invisible scan pulses; the pod stays mounted.
        if (Shot->GetDesign() && Shot->GetDesign()->damage<0 && !Shot->GetDesign()->graphic_type) continue;
        Ship* Owner=const_cast<Ship*>(Shot->Owner());
        if(Owner && !Region->GetShips().contains(Owner))Owner=nullptr;
        // Match the owner's presentation offset. These spheres never collide in UE:
        // simulation shots remain authoritative for movement and damage.
        const FVector Offset=Owner ? GetVisualSpawnLocationForRuntimeShip(Owner)-ConvertLegacyShipLocationToUE(Owner->GetLocation()) : FVector::ZeroVector;
        Ship* TargetShip=SimObject::ToShip(Shot->GetTarget());
        if(TargetShip && !Region->GetShips().contains(TargetShip))TargetShip=nullptr;
        auto VisualPoint=[this,Region,Owner,TargetShip,Offset](const FVector& Point){
            if (GetPresentationUnitsPerMeter(Region) != SSWWorldPresentation::LegacyUnitsPerMeter)
                return GetVisualLocationForRegion(Region, Point);
            FVector Result=ConvertLegacyShipLocationToUE(Point)+Offset;
            if(TargetShip && Owner){
                const FVector Leg=TargetShip->GetLocation()-Owner->GetLocation();
                const double Along=Leg.SizeSquared()>SMALL_NUMBER?FMath::Clamp(
                    FVector::DotProduct(Point-Owner->GetLocation(),Leg)/Leg.SizeSquared(),0.0,1.0):0.0;
                const FVector TargetOffset=GetVisualSpawnLocationForRuntimeShip(TargetShip)-ConvertLegacyShipLocationToUE(TargetShip->GetLocation());
                Result+=(TargetOffset-Offset)*Along;
            }
            return Result;
        };
        FVector Position=VisualPoint(Shot->GetLocation());
        auto MountProjectileClass = [Owner, Shot]() -> UClass*
        {
            if (AShipActor* Shooter = Owner ? Owner->GetNativePresentation() : nullptr; IsValid(Shooter))
                return Shooter->GetRuntimeWeaponProjectileClass(Shot->GetSourceWeapon());
            return nullptr;
        };
        if(Shot->IsPrimary()){
            if(Shot->IsBeam() && Shot->GetDesign()){
                const FVector Start=VisualPoint(Shot->GetOrigin());
                Alive.Add(Shot);
                ABeamWeaponActor* Beam=Cast<ABeamWeaponActor>(ProjectileVisuals.FindRef(Shot).Get());
                if(!Beam){
                    UClass* Override = MountProjectileClass();
                    if (!Override && Shot->GetDesign()) Override=WeaponBlueprintResolver::ResolveProjectile(ANSI_TO_TCHAR(Shot->GetDesign()->projectile.data()));
                    const TSubclassOf<ABeamWeaponActor> BeamClass = Override && Override->IsChildOf(ABeamWeaponActor::StaticClass())
                        ? TSubclassOf<ABeamWeaponActor>(Override)
                        : ABeamWeaponActor::BlueprintClassForWeapon(ANSI_TO_TCHAR(Shot->GetDesign()->name.data()));
                    const FString WeaponName = ANSI_TO_TCHAR(Shot->GetDesign()->name.data());
                    if (Pool)
                    {
                        Beam = Cast<ABeamWeaponActor>(Pool->AcquireProjectile(BeamClass.Get(), Start, FRotator::ZeroRotator));
                        if (Beam)
                            Beam->BeginPooledSimulationBeam(WeaponName, Start, Position, UnitsPerMeter);
                    }
                    else
                    {
                        Beam = ABeamWeaponActor::SpawnBeam(World, BeamClass, Start, Position, nullptr, UnitsPerMeter);
                        if (Beam)
                            Beam->BeginSimulationBeam(WeaponName);
                    }
                    if (Beam)
                        ProjectileVisuals.Add(Shot, Beam);
                }
                if(Beam){Beam->SetPresentationClock(bPresentationPaused,TimeCompression);Beam->SetBeamPoints(Start,Position);
                    Beam->SetMiningContact(Shot->HasMiningContact(),Shot->GetMiningContactMineral(),Shot->GetMiningCrystal());}
                else DrawDebugLine(World,Start,Position,FColor::Cyan,false,0.0f,0,2.0f*UnitsPerMeter);
            }
            else if (Shot->GetDesign() && Shot->GetDesign()->graphic_type == Graphic::BOLT)
            {
                Alive.Add(Shot);
                ABoltWeaponActor* Bolt = Cast<ABoltWeaponActor>(ProjectileVisuals.FindRef(Shot).Get());
                const FVector Direction = ConvertLegacyShipLocationToUE(Shot->GetVelocity()).GetSafeNormal();
                if (!Bolt && ProjectileVisuals.Num() < 512)
                {
                    UClass* Override = MountProjectileClass();
                    if (!Override && Shot->GetDesign()) Override=WeaponBlueprintResolver::ResolveProjectile(ANSI_TO_TCHAR(Shot->GetDesign()->projectile.data()));
                    const TSubclassOf<ABoltWeaponActor> BoltClass = Override && Override->IsChildOf(ABoltWeaponActor::StaticClass())
                        ? TSubclassOf<ABoltWeaponActor>(Override) : ABoltWeaponActor::BlueprintClassForWeapon(
                            ANSI_TO_TCHAR(Shot->GetDesign()->name.data()));
                    FActorSpawnParameters Params;
                    Params.ObjectFlags |= RF_Transient;
                    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                    if(Pool)
                        Bolt=Pool->Acquire(BoltClass,Position,Direction.Rotation());
                    else Bolt=World->SpawnActor<ABoltWeaponActor>(BoltClass,Position,Direction.Rotation(),Params);
                    if (Bolt)
                    {
                        const bool bDeltaBolt =
                            FCStringAnsi::Stricmp(Shot->GetDesign()->name.data(), "Delta Cannon") == 0;
                        Bolt->BeginSimulationFlight(bDeltaBolt,UnitsPerMeter);
                        ProjectileVisuals.Add(Shot, Bolt);
                    }
                }
                if (Bolt) Bolt->SetActorLocationAndRotation(Position, Direction.Rotation());
            }
            else{
                DrawDebugLine(World,VisualPoint(Shot->GetOrigin()),Position,FColor::Yellow,false,0.0f,0,2.0f*UnitsPerMeter);
            }
            continue;
        }
        Alive.Add(Shot);
        AActor* ExistingVisual = ProjectileVisuals.FindRef(Shot).Get();
        const WeaponDesign* ShotDesign = Shot->GetDesign();
        FRotator MissileRotation = FRotationMatrix::MakeFromXZ(
            ConvertLegacyShipLocationToUE(Shot->GetHeading()),
            ConvertLegacyShipLocationToUE(Shot->GetCam().vup())).Rotator();
        // The visible hull trails the sim pose while turning. Keep the mesh
        // in the same displayed frame during release, then fade the last offset.
        if (Shot->IsReleasingFromRack() && Owner)
        {
            if (const auto* Hull = Owner->GetNativePresentation(); IsValid(Hull) && !Hull->IsHidden())
            {
                const auto SimRotation = FRotationMatrix::MakeFromXZ(
                    ConvertLegacyShipLocationToUE(Owner->GetCam().vpn()),
                    ConvertLegacyShipLocationToUE(Owner->GetCam().vup())).ToQuat();
                const FVector Origin = GetVisualSpawnLocationForRuntimeShip(Owner);
                auto& Pose = ReleasePoses.FindOrAdd(Shot);
                Pose.Rotation = (Hull->GetActorQuat() * SimRotation.Inverse()).GetNormalized();
                Pose.Offset = Hull->GetActorLocation() + Pose.Rotation.RotateVector(Position - Origin) - Position;
                Pose.Weight = 1.;
            }
        }
        if (auto* Pose = ReleasePoses.Find(Shot))
        {
            if (!Shot->IsReleasingFromRack() && !bPresentationPaused)
                Pose->Weight = FMath::Max(0., Pose->Weight - FMath::Max(0., Seconds) / .18);
            const double Blend = FMath::SmoothStep(0., 1., Pose->Weight);
            Position += Pose->Offset * Blend;
            MissileRotation = (FQuat::Slerp(FQuat::Identity, Pose->Rotation, Blend) * MissileRotation.Quaternion()).Rotator();
            if (Pose->Weight <= 0.) ReleasePoses.Remove(Shot);
        }
        if (!ExistingVisual && ProjectileVisuals.Num() < 512 && ShotDesign)
        {
            UClass* MissileClass = MountProjectileClass();
            if (!MissileClass) MissileClass = WeaponBlueprintResolver::ResolveProjectile(ANSI_TO_TCHAR(ShotDesign->projectile.data()));
            if (!MissileClass) MissileClass = WeaponBlueprintResolver::Resolve(
                ANSI_TO_TCHAR(ShotDesign->model.data()), ANSI_TO_TCHAR(ShotDesign->name.data()));
            if (MissileClass)
            {
                FActorSpawnParameters MissileParams;
                MissileParams.ObjectFlags |= RF_Transient;
                MissileParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                ExistingVisual = Pool && UBoltVisualPoolSubsystem::Supports(MissileClass)
                    ? Pool->AcquireProjectile(MissileClass, Position, MissileRotation)
                    : World->SpawnActor<AActor>(MissileClass, Position, MissileRotation, MissileParams);
                if (ExistingVisual)
                {
                    // Visual only: legacy SimShot controls flight, impacts and lifetime.
                    ExistingVisual->SetActorScale3D(ExistingVisual->GetActorScale3D() * UnitsPerMeter);
                    if (auto* Missile = Cast<AMissileActor>(ExistingVisual))
                    {
                        Missile->SelectFlightBody(Owner ? Cast<AEagleShipActor>(Owner->GetNativePresentation()) : nullptr,UnitsPerMeter);
                        Missile->BeginSimulationFlight(!Shot->IsReleasingFromRack());
                    }
                    else
                        MissileFlightPresentation::Release(ExistingVisual);
                    ProjectileVisuals.Add(Shot, ExistingVisual);
                }
            }
        }
        if (ExistingVisual)
        {
            ExistingVisual->SetActorLocationAndRotation(Position, MissileRotation);
            if (auto* Missile = Cast<AMissileActor>(ExistingVisual))
                Missile->SetSimulationExhaust(!Shot->IsReleasingFromRack() && Shot->GetThrust()>UE_SMALL_NUMBER,bPresentationPaused,TimeCompression);
            continue;
        }
        AStaticMeshActor* Visual=nullptr;
        if(ProjectileVisuals.Num()<512){
            if(!ProjectileFallbackMesh)ProjectileFallbackMesh=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere.Sphere"));
            UStaticMesh* Mesh=ProjectileFallbackMesh;
            const WeaponDesign* Design=Shot->GetDesign();
            const FString Model=Design?FString(ANSI_TO_TCHAR(Design->model.data())):FString();
            // A UE object path in the existing model field can supply the later asset.
            if(Model.StartsWith(TEXT("/Game/"))){
                if(!ProjectileMeshes.Contains(Model))ProjectileMeshes.Add(Model,LoadObject<UStaticMesh>(nullptr,*Model));
                if(ProjectileMeshes[Model])Mesh=ProjectileMeshes[Model];
            }
            if(!Mesh)continue;
            FActorSpawnParameters Params;Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            Params.ObjectFlags|=RF_Transient;
            Visual=World->SpawnActor<AStaticMeshActor>(Position,FRotator::ZeroRotator,Params);
            if(!Visual)continue;
            auto* Component=Visual->GetStaticMeshComponent();Component->SetMobility(EComponentMobility::Movable);
            Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);Component->SetCastShadow(false);
            Component->SetStaticMesh(Mesh);
            Visual->SetActorScale3D(FVector((Mesh==ProjectileFallbackMesh ? 0.1 : 1.0) * UnitsPerMeter));
            ProjectileVisuals.Add(Shot,Visual);
        }
        if (Visual) Visual->SetActorLocationAndRotation(Position, MissileRotation);
    }
    for (auto It = ReleasePoses.CreateIterator(); It; ++It)
        if (!Alive.Contains(It.Key())) It.RemoveCurrent();
    for(auto It=ProjectileVisuals.CreateIterator();It;++It)if(!Alive.Contains(It.Key()))
    {
        if(auto* Actor=It.Value().Get())
        {
            if(Pool) Pool->Release(Actor);
            else Actor->Destroy();
        }
        It.RemoveCurrent();
    }
}

double USSWRuntimeSubsystem::GetPresentationUnitsPerMeter(SimRegion* Region) const
{
    static const bool bLegacySpaceScale = FParse::Param(FCommandLine::Get(), TEXT("SSWLegacySpaceScale"));
    return !bLegacySpaceScale && SimInstance && !SimInstance->IsNetworked() && Region && !Region->GetTerrain()
        ? SSWWorldPresentation::FullSizeUnitsPerMeter
        : SSWWorldPresentation::LegacyUnitsPerMeter;
}

FVector USSWRuntimeSubsystem::GetVisualLocationForRegion(SimRegion* Region, const FVector& SimPoint) const
{
    ASystemSceneBuilder* Builder = MissionPresentationBuilder.Get();
    Sim* LiveSim = Sim::GetSim();
    SimRegion* Active = LiveSim ? LiveSim->GetActiveRegion() : nullptr;
    FVector Origin = FVector::ZeroVector;
    if (Builder && Active && Region)
        Origin = Builder->GetActorLocation() + ConvertLegacyShipLocationToUE(OtherHand(Region->GetLocation() - Active->GetLocation()))
            * GetPresentationUnitsPerMeter(Region);
    return SSWWorldPresentation::ProjectRegionPoint(Origin, SimPoint, GetPresentationUnitsPerMeter(Region));
}

void USSWRuntimeSubsystem::PrepareSurfaceFlightPlan(SimRegion* Region)
{
    Sim* LiveSim = Sim::GetSim();
    Terrain* Ground = Region ? Region->GetTerrain() : nullptr;
    if (!LiveSim || !Ground) return;
    int32 PreparedPoints = 0;
    ListIter<SimElement> Elements = LiveSim->GetElements();
    while (++Elements)
    {
        SimElement* Element = Elements.value();
        if (!Element || Element->IsSquadron()) continue;
        Ship* Lead = Element->GetShip(1);
        if (!Lead || Lead->GetRegion()!=Region || Lead->IsGroundUnit()) continue;
        FVector Previous = OtherHand(Lead->GetLocation());
        ListIter<Instruction> Plan = Element->GetFlightPlan();
        while (++Plan)
        {
            Instruction* Point = Plan.value();
            if (!Point) continue;
            const double Before = Point->GetLocation().Z;
            if (!SurfaceFlightRoute::PrepareWaypoint(*Point, Region, Region->GetName(), Previous,
                [Ground](double X, double Y) { return Ground->Height(-X, Y); })) continue;
            ++PreparedPoints;
            if (Previous.Z>Before)
            {
                UE_LOG(LogSSWRuntime, Display, TEXT("[SurfaceRoute] Raised '%hs' flight waypoint above live terrain to %.1f m"), Element->GetName().data(), Previous.Z);
            }
        }
    }
    bSurfaceFlightPlanPrepared = PreparedPoints > 0;
}

void USSWRuntimeSubsystem::ClearMissionWaypoints()
{
    for (auto& Pair : MissionWaypoints) if (Pair.Value.IsValid()) Pair.Value->Destroy();
    MissionWaypoints.Empty();
    WaypointRefreshSeconds = 0;
    bSurfaceFlightPlanPrepared = false;
    WaypointClass = nullptr;
    bWaypointClassResolved = false;
}

void USSWRuntimeSubsystem::UpdateMissionWaypoints()
{
    Sim* LiveSim = Sim::GetSim();
    UWorld* World = GetWorld();
    ASystemSceneBuilder* Builder = MissionPresentationBuilder.Get();
    if (!LiveSim || !LiveSim->GetMission() || !World || !Builder) return;
    if (!bWaypointClassResolved)
    {
        bWaypointClassResolved = true;
        WaypointClass = LoadClass<AWaypointActor>(nullptr, TEXT("/Game/Models/Waypoint/BP_Waypoint.BP_Waypoint_C"));
        if (!WaypointClass) WaypointClass = LoadClass<AWaypointActor>(nullptr, TEXT("/Game/Actors/BP_Waypoint.BP_Waypoint_C"));
        if (!WaypointClass) UE_LOG(LogSSWRuntime, Warning, TEXT("Create /Game/Actors/BP_Waypoint with the supplied editor script. Using native plumbob markers."));
    }
    TSet<FString> ActiveKeys;
    ListIter<SimElement> Elements = LiveSim->GetElements();
    while (++Elements)
    {
        SimElement* Element = Elements.value();
        if (!Element || Element->IsFinished() || Element->IsSquadron()) continue;
        ListIter<Instruction> Plan = Element->GetFlightPlan();
        int32 Index = 0;
        while (++Plan)
        {
            Instruction* Point = Plan.value();
            ++Index;
            if (!Point || !Point->GetRegion()) continue;
            const FString Key = FString::Printf(TEXT("%d:%d"), Element->GetIdentity(), Index);
            ActiveKeys.Add(Key);
            AWaypointActor* Actor = MissionWaypoints.FindRef(Key).Get();
            if (!IsValid(Actor))
            {
                FActorSpawnParameters Params;
                Params.Owner = Builder;
                Params.OverrideLevel = Builder->GetLevel();
                Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                UClass* Class = WaypointClass ? WaypointClass.Get() : AWaypointActor::StaticClass();
                Actor = World->SpawnActor<AWaypointActor>(Class, FVector::ZeroVector, FRotator::ZeroRotator, Params);
                if (!Actor) continue;
                MissionWaypoints.Add(Key, Actor);
            }
            Ship* RadiusShip = LiveSim->GetPlayerShip();
            if (!RadiusShip || RadiusShip->GetElement() != Element) RadiusShip = Element->GetShip(1);
            Actor->SetArrivalHullRadius(RadiusShip ? RadiusShip->GetNavigationHullRadius() : 0.0);
            Actor->ElementIdentity = Element->GetIdentity();
            Actor->WaypointIndex = Index;
            Actor->SectorName = ANSI_TO_TCHAR(Point->GetRegionName());
            Actor->Description = ANSI_TO_TCHAR(Point->GetDescription());
            Actor->LegacyLocation = Point->GetLocation();
            Actor->bNextWaypoint = Point == Element->GetNextNavPoint();
            Actor->SetActorLocation(GetVisualLocationForRegion(Point->GetRegion(), OtherHand(Point->GetLocation())));
            const Ship* Player=LiveSim->GetPlayerShip();
            const bool OwnRoute=Player && Player->GetElement()==Element;
            const bool InSector=Point->GetRegion()==LiveSim->GetActiveRegion();
            Actor->SetActorScale3D(FVector(GetPresentationUnitsPerMeter(Point->GetRegion())));
            Actor->RefreshAppearance(OwnRoute && InSector && Point->GetStatus()<=INSTRUCTION_STATUS::ACTIVE);
            Actor->SetActorEnableCollision(false);
#if WITH_EDITOR
            Actor->SetActorLabel(FString::Printf(TEXT("NAV %hs %d"), Element->GetName().data(), Index));
#endif
        }
    }
    SimRegion* Sector = LiveSim->GetActiveRegion();
    OrbitalRegion* Orbit = Sector ? Sector->GetOrbitalRegion() : nullptr;
    Orbital* Body = Orbit ? Orbit->Primary() : nullptr;
    auto* Environment = GetGameInstance()->GetSubsystem<UStarshatterEnvironmentSubsystem>();
    if (Body && Environment)
    {
        const FString BodyName = UTF8_TO_TCHAR(Body->GetName());
        const FMoon* Moon = Environment->MoonMapByName.Find(BodyName);
        const FPlanet* Planet = Moon ? nullptr : Environment->PlanetMapByName.Find(BodyName);
        const TArray<FNamedBodyLocation>* Locations = Moon ? &Moon->Locations : Planet ? &Planet->Locations : nullptr;
        if (Locations)
            for (const FNamedBodyLocation& Location : *Locations)
            {
                if (Location.Name.IsEmpty() || Location.Position.ContainsNaN()) continue;
                const bool bJanekStation = BodyName == TEXT("Janek") && Location.Name == TEXT("Janek Station");
                if (bJanekStation && Sector->GetTerrain()) continue;
                const FString Key = FString::Printf(TEXT("Location:%hs:%s:%s"), Sector->GetName(), *BodyName, *Location.Name);
                ActiveKeys.Add(Key);
                AWaypointActor* Actor = MissionWaypoints.FindRef(Key).Get();
                if (!IsValid(Actor))
                {
                    FActorSpawnParameters Params;
                    Params.Owner = Builder;
                    Params.OverrideLevel = Builder->GetLevel();
                    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                    Actor = World->SpawnActor<AWaypointActor>(Params);
                    if (!Actor) continue;
                    Actor->NamedLocationType = StaticEnum<ELocationType>()->GetDisplayNameTextByValue(static_cast<int64>(Location.Type)).ToString();
                    Actor->Description = Location.Name;
                    Actor->SectorName = UTF8_TO_TCHAR(Sector->GetName());
                    Actor->bShowWorldLabel = true;
                    Actor->RefreshAppearance(true);
                    MissionWaypoints.Add(Key, Actor);
                }
                Actor->LegacyLocation = Body->Location() + Location.Position - Sector->GetLocation();
                FVector PlanetCenter;
                FString PlanetName;
                AActor* PlanetActor = nullptr;
                if (bJanekStation && Builder->GetFocusedMissionBodyWorldLocation(Body, PlanetCenter, PlanetName, &PlanetActor))
                {
                    Actor->SetActorLocation(PlanetCenter + FVector(Location.Position.Y, -Location.Position.X, Location.Position.Z));
                    if (Actor->GetAttachParentActor() != PlanetActor)
                        Actor->AttachToActor(PlanetActor, FAttachmentTransformRules::KeepWorldTransform);
                }
                else
                {
                    Actor->SetActorLocation(GetVisualLocationForRegion(Sector, OtherHand(Actor->LegacyLocation)));
                    Actor->SetActorScale3D(FVector(GetPresentationUnitsPerMeter(Sector)));
                }
            }
    }
    for (auto It = MissionWaypoints.CreateIterator(); It; ++It)
        if (!ActiveKeys.Contains(It.Key())) { if (It.Value().IsValid()) It.Value()->Destroy(); It.RemoveCurrent(); }
}
