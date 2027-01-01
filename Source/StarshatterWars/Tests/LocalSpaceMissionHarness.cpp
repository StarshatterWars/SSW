#if WITH_EDITOR && !UE_BUILD_SHIPPING

#include "AgentCatalogSubsystem.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CoreDelegates.h"
#include "StarshatterPlayerSubsystem.h"
#include "Engine/World.h"
#include "Engine/DataTable.h"
#include "HAL/IConsoleManager.h"
#include "MenuScreen.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Mission.h"
#include "MissionBriefingDlg.h"
#include "MissionElement.h"
#include "Instruction.h"
#include "PlayerCharacter.h"
#include "MissionEvent.h"
#include "RadioView.h"
#include "SSWGameInstance.h"
#include "SSWRuntimeSubsystem.h"
#include "Sim.h"
#include "SimElement.h"
#include "Ship.h"
#include "Shield.h"
#include "OrionShipActor.h"
#include "FalconShipActor.h"
#include "StarshatterGameDataSubsystem.h"
#include "OrionDefenseExercise.h"
#include "Hangar.h"
#include "SceneViewExtension.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "WeaponGroup.h"
#include "Weapon.h"
#include "SimContact.h"
#include "ShipDesignRegistry.h"
#include "WeaponDesignRegistry.h"
#include "SimRegion.h"
#include "LastMileProbe.inl"

namespace
{
// The normal flight camera can reclaim the player view target during manoeuvres.
// Override only the local rendered viewpoint for the duration of the film ticker.
struct FSalvoView final : FSceneViewExtensionBase
{
    explicit FSalvoView(const FAutoRegister& Token) : FSceneViewExtensionBase(Token) {}
    TWeakObjectPtr<AShipActor> Carrier;
    void SetupViewPoint(APlayerController* Player, FMinimalViewInfo& View) override
    {
        const auto* Hull = Carrier.Get();
        if (!Hull || !Player || Player->GetWorld()!=Hull->GetWorld()) return;
        const FVector Center = Hull->GetActorLocation();
        const bool Close = FParse::Param(FCommandLine::Get(), TEXT("SSWOrison")) ||
                           FParse::Param(FCommandLine::Get(), TEXT("SSWTirVaren"));
        const FVector Offset = Hull->GetActorQuat().RotateVector(Close ? FVector(490.,-1040.,1540.) : FVector(1500.,-4400.,1500.));
        View.Location = Center + Offset * Hull->GetPresentationUnitsPerMeter();
        View.Rotation = (-Offset).Rotation();
        View.FOV = 52.f;
    }
};

// Editor-only paint inspection. Follow the rendered bounds so imported pivots
// and fighter-specific scales cannot put the subject outside the frame.
struct FFighterPaintView final : FSceneViewExtensionBase
{
    explicit FFighterPaintView(const FAutoRegister& Token) : FSceneViewExtensionBase(Token) {}
    TWeakObjectPtr<AShipActor> Fighter;
    int32 Angle = 0;
    void SetupViewPoint(APlayerController* Player, FMinimalViewInfo& View) override
    {
        const auto* ShipActor = Fighter.Get();
        if (!ShipActor || !Player || Player->GetWorld()!=ShipActor->GetWorld() || !ShipActor->HullMesh) return;
        const auto& Bounds = ShipActor->HullMesh->Bounds;
        if (Bounds.SphereRadius <= 0.) return;
        static const FVector Views[] = { {0.,-1.,1.5}, {.6,1.,.45}, {0.,1.,2.}, {-.6,-1.,.4}, {0.,-1.,-1.5} };
        const FVector Direction = ShipActor->GetActorQuat().RotateVector(Views[Angle % UE_ARRAY_COUNT(Views)].GetSafeNormal());
        View.Location = Bounds.Origin + Direction * Bounds.SphereRadius * 3.3;
        View.Rotation = (-Direction).Rotation();
        View.FOV = 48.f;
    }
};

struct FOrionSalvoReview
{
    TSharedPtr<FSalvoView, ESPMode::ThreadSafe> ReviewCamera;
    int Wave = 0;
    uint64 Sequence = 0;
    int Intercepts = 0;
    int Released = 0;
    FVector ObserverStart = FVector::ZeroVector;
    double MaxTravel = 0.;
    bool Ready = false;
    bool Measuring = false;
    int LastAirborne = -1;
    int LastState = -1;
    bool Run(Sim& Simulation, Ship& Pilot, double Elapsed)
    {
        auto* Area = Pilot.GetRegion();
        if (!Area || !Simulation.HasSimulationAuthority()) return false;
        const bool Orison = FParse::Param(FCommandLine::Get(), TEXT("SSWOrison"));
        const bool TirVaren = FParse::Param(FCommandLine::Get(), TEXT("SSWTirVaren"));
        const bool LightCarrier = Orison || TirVaren;
        const char* TargetName = Orison ? "Orison" : TirVaren ? "Tir Varen" : "Orion";
        if (!Ready) ObserverStart = Pilot.GetLocation();
        MaxTravel = FMath::Max(MaxTravel, FVector::Distance(Pilot.GetLocation(),ObserverStart));
        if (!Ready)
        {
            const auto* Table = LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_CombatGroup.DT_CombatGroup"));
            const auto* Group = Table ? Table->FindRow<FS_CombatGroup>(
                Orison ? TEXT("81st Light Carrier Group [Orison]") :
                TirVaren ? TEXT("82nd Light Carrier Group [Tir Varen]") : TEXT("4th CVBG [Orion]"),TEXT("Salvo")) : nullptr;
            if (!Group || Group->Unit.Num()!=(LightCarrier ? 4 : 5)) return false;
            const auto& Cam = Pilot.GetCam();
            // Present the incoming streams across the frame rather than along the lens.
            Camera Formation;
            Formation.Clone(Cam);
            Formation.Yaw(PI * .38);
            const FVector Center = Pilot.GetLocation() + Cam.vpn()*13200.;
            const FVector Offsets[] = {FVector::ZeroVector,Cam.vrt()*3000.,Cam.vrt()*-3000.,Cam.vpn()*-3500.,Cam.vpn()*3500.};
            int Index=0;
            for (const auto& Unit : Group->Unit)
            {
                const bool Escort = LightCarrier && Unit.UnitName != ANSI_TO_TCHAR(TargetName);
                if (Escort && FParse::Param(FCommandLine::Get(),TEXT("SSWIsolateCVL"))) continue;
                auto* Hull = ShipDesignRegistry::FindLegacy(FName(*Unit.UnitDesign));
                if (!Hull)
                {
                    UE_LOG(LogTemp,Warning,TEXT("[OrionSalvo] missing design %s"), *Unit.UnitDesign);
                    return false;
                }
                const auto Position = Center + Offsets[Index++];
                auto* Vessel = Area->FindShip(TCHAR_TO_UTF8(*Unit.UnitName));
                if (!Vessel && !LightCarrier) Vessel = Simulation.CreateShip(TCHAR_TO_UTF8(*Unit.UnitName),TCHAR_TO_UTF8(*Unit.UnitRegnum),
                    Hull, Area->GetName(),Position,Pilot.GetIFF());
                if (!Vessel || Vessel==&Pilot || Vessel->GetIFF()!=Pilot.GetIFF()) return false;
                if (LightCarrier && !Escort)
                {
                    auto* Bay = Vessel->GetHangar();
                    Ship* Home=Pilot.GetElement()?Pilot.GetElement()->GetCarrier():nullptr;
                    if (!Home) Home=Pilot.GetCarrier();
                    UE_LOG(LogTemp,Display,TEXT("[CVLHome] expected=%hs actual=%hs squadrons=%d"),TargetName,
                        Home?Home->GetName():"none",Bay?Bay->NumSquadrons():0);
                    if (Home!=Vessel || !Bay || Bay->NumSquadrons()!=2) return false;
                    const TCHAR* Wings[] = {
                        Orison ? TEXT("281st Intercept Squadron [Black Kites]") : TEXT("282nd Intercept Squadron [Moonlances]"),
                        Orison ? TEXT("291st Fighter Squadron [Star Owls]") : TEXT("292nd Fighter Squadron [Night Arrows]")};
                    for (const TCHAR* Row : Wings)
                    {
                        const auto* Wing = Table->FindRow<FS_CombatGroup>(FName(Row),TEXT("CVL"));
                        if (!Wing || Wing->Unit.Num()!=1) return false;
                        const auto& Craft = Wing->Unit[0];
                        const auto* Fighter=ShipDesignRegistry::FindLegacy(FName(*Craft.UnitDesign));
                        const int S = Row == Wings[0] ? 0 : 1;
                        if (!Fighter || Bay->SquadronDesign(S)!=Fighter || Bay->SquadronSize(S)!=Craft.UnitCount ||
                            FCStringAnsi::Stricmp(Bay->SquadronName(S).data(),TCHAR_TO_UTF8(*Wing->Name))!=0) return false;
                        UE_LOG(LogTemp,Display,TEXT("[CVLWing] %s %s x%d"),*Wing->Name,*Craft.UnitDesign,Craft.UnitCount);
                    }
                }
                if (Escort)
                {
                    if (Vessel->Design()!=Hull) return false;
                    UE_LOG(LogTemp,Display,TEXT("[CVLEscort] carrier=%hs ship=%hs design=%s"),
                        TargetName,Vessel->GetName(),*Unit.UnitDesign);
                }
                Vessel->CloneCam(Formation);
                Vessel->MoveTo(Position);
                Vessel->SetVelocity(Pilot.GetVelocity());
                Vessel->SetEMCON(3);
                if (auto* Screen=Vessel->GetShield())
                {
                    Screen->SetPowerOn();
                    Screen->SetPowerLevel(100);
                }
                for (ListIter<WeaponGroup> Groups=Vessel->GetWeapons(); ++Groups;)
                    for (ListIter<Weapon> Gun=Groups->GetWeapons(); ++Gun;)
                        if (Gun->CanTarget(uint32(CLASSIFICATION::DRONE)))
                        {
                            Gun->SetPowerOn();
                            Gun->SetFiringOrders(WeaponsOrders::POINT_DEFENSE);
                            UE_LOG(LogTemp, Display, TEXT("[SalvoStock] ship=%hs slot=%d gun=%hs ammo=%d"),
                                Vessel->GetName(),Gun->GetIndex(),Gun->Design()->name.data(),Gun->Ammo());
                        }
            }
            auto* Raider = ShipDesignRegistry::FindLegacy("Broadsword");
            if (!Raider || !Simulation.CreateShip("Exercise Raider","",Raider,Area->GetName(),
                Center+Cam.vrt()*40000.,LightCarrier ? 3 : 2)) return false;
            UE_LOG(LogTemp,Display,TEXT("[OrionSalvo] Formation staged"));
            Ready=true;
            Sequence=Area->LastCombatSequence();
        }
        auto* Carrier=Area->FindShip(TargetName);
        auto* Attacker=Area->FindShip("Exercise Raider");
        auto* Round=WeaponDesignRegistry::FindLegacy("Hammer");
        if (!Carrier || !Attacker || !Round || Carrier->IsDead())
        {
            if (LightCarrier)
                UE_LOG(LogTemp,Display,TEXT("[CVLEnd] target=%hs present=%d dead=%d waves=%d"),TargetName,
                    Carrier!=nullptr,Carrier && Carrier->IsDead(),Wave);
            return false;
        }
        if (FParse::Param(FCommandLine::Get(),TEXT("SSWSalvoFilm")))
        {
            if (auto* Hull = Carrier->GetNativePresentation(); IsValid(Hull))
            {
                if (!ReviewCamera)
                    ReviewCamera = FSceneViewExtensions::NewExtension<FSalvoView>();
                if (LightCarrier && !ReviewCamera->Carrier.IsValid())
                    UE_LOG(LogTemp,Display,TEXT("[CVLCheck] ship=%hs actor=%s"),TargetName,*Hull->GetClass()->GetPathName());
                ReviewCamera->Carrier = Hull;
            }
        }
        const auto Last=Area->LastCombatSequence();
        while (Sequence<Last)
            if (const auto* Event=Area->CombatRecord(++Sequence))
            {
                if (Event->Kind==SimRegion::ECombatKind::Intercept) ++Intercepts;
                if (Event->Kind==SimRegion::ECombatKind::Release)
                {
                    ++Released;
                    UE_LOG(LogTemp,Display,TEXT("[SalvoDefense] incoming=%d source=%d round=%d"),
                        Event->TargetId,Event->SourceId,Event->ProjectileId);
                }
            }
        if (!Measuring && Elapsed>=4.)
        {
            Measuring=true;
            if (auto* Limit=IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))
                Limit->Set(FParse::Param(FCommandLine::Get(),TEXT("SSWSalvoFilm")) ? 30.f : 90.f,ECVF_SetByConsole);
        }
        if (LightCarrier)
        {
            auto* Bay=Carrier->GetHangar();
            int Airborne=0;
            for (int S=0; S<Bay->NumSquadrons(); ++S)
                for (int I=0; I<Bay->SquadronSize(S); ++I)
                {
                    const auto* Slot=Bay->GetSlot(S,I);
                    auto* Fighter=Bay->GetShip(Slot);
                    if (Bay->GetState(Slot)==Hangar::ACTIVE && Fighter && Fighter!=&Pilot && !Fighter->IsDead() &&
                        Fighter->GetFlightPhase()==EOPSMode::ACTIVE &&
                        FVector::Distance(Fighter->GetLocation(),Carrier->GetLocation())>700.) ++Airborne;
                }
            const int State=Bay->GetState(Bay->GetSlot(0,0));
            if (LastState!=State || LastAirborne!=Airborne)
            {
                UE_LOG(LogTemp,Display,TEXT("[CVLFlight] ship=%hs time=%.1f state=%d airborne=%d"),TargetName,Elapsed,State,Airborne);
                if (Airborne>=2 && LastAirborne<2)
                    FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() /
                        FString::Printf(TEXT("CVL-%hs-CAP.png"),TargetName),false,false);
                LastState=State;
                LastAirborne=Airborne;
            }
        }
        // First wave triggers scramble during the normal 15-second hold.
        // Wait for realistic preparation and launch before the sustained raid.
        const double WaveStart = LightCarrier && Wave>0 ? 90. : 6.;
        if (Wave<OrionExercise::Waves && Elapsed>=WaveStart+.75*Wave)
        {
            OrionExercise::Launch(*Area,*Attacker,*Carrier,*Round,Wave++,true);
            // Provide the same verified inbound tracks as the headless exercise.
            for (auto* Shot:Area->GetProjectiles())
            {
                if (Shot->Owner()!=Attacker || Shot->GetDesign()!=Round || Shot->GetLife()<=0 ||
                    Carrier->FindContact(Shot)) continue;
                auto* Fix=new SimContact(Shot,0.f,1.f);
                Fix->UpdateTrack();
                Carrier->GetContactList().append(Fix);
            }
            if (LightCarrier && (Wave==2 || Wave==4 || Wave==6 || Wave==8))
                FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() /
                    FString::Printf(TEXT("CVL-%hs-%d.png"),TargetName,Wave),false,false);
            if (!FParse::Param(FCommandLine::Get(),TEXT("SSWSalvoFilm")) && (Wave==4 || Wave==7))
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                    FPaths::ProjectSavedDir()/FString::Printf(TEXT("OrionSalvo-%d.png"),Wave)),true,false);
            UE_LOG(LogTemp,Display,TEXT("[OrionSalvo] wave=%d incoming=%d"),Wave,Wave*OrionExercise::PerWave);
        }
        if (Elapsed>=(LightCarrier ? 101. : 17.))
        {
            int Live=0;
            for (auto* Shot:Area->GetProjectiles())
                if (Shot->Owner()==Attacker && Shot->GetDesign()==Round && Shot->GetLife()>0) ++Live;
            UE_LOG(LogTemp,Display,TEXT("[OrionSalvo] waves=%d region intercepts=%d releases=%d observerTravel=%.3fm live=%d"),Wave,Intercepts,Released,MaxTravel,Live);
        }
        return true;
    }
};

void StartLocalSpaceMission(const TArray<FString>& Args, UWorld* World)
{
    int32 PerfMission = 0;
    const bool bPerfGame = World && World->WorldType == EWorldType::Game &&
        FParse::Value(FCommandLine::Get(), TEXT("SSWPerfMission="), PerfMission) && PerfMission > 0;
    if (!World || (World->WorldType != EWorldType::PIE && !bPerfGame) || World->GetNetMode() != NM_Standalone ||
        !FParse::Param(FCommandLine::Get(), TEXT("SSWPerfCapture")))
        return;

    auto* Game = Cast<USSWGameInstance>(World->GetGameInstance());
    auto* Catalog = Game ? Game->GetSubsystem<UAgentCatalogSubsystem>() : nullptr;
    auto* Runtime = Game ? Game->GetSubsystem<USSWRuntimeSubsystem>() : nullptr;
    TArray<UUserWidget*> Widgets;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UMenuScreen::StaticClass(), false);
    auto* Menu = Widgets.IsEmpty() ? nullptr : Cast<UMenuScreen>(Widgets[0]);
    if (!Menu || !Catalog || !Runtime)
    {
        UE_LOG(LogTemp, Error, TEXT("[SpaceMissionQA] Menu or gameplay systems are unavailable."));
        return;
    }

    const int32 AuthoredId = Args.IsEmpty() ? 213 : FCString::Atoi(*Args[0]);
    if (AuthoredId <= 0 || AuthoredId >= 10000)
        return;
    const TGuardValue<bool> SkipPreparation(Menu->bSkipMissionPreparation, true);
    const bool bSmoke = FParse::Param(FCommandLine::Get(), TEXT("SSWMissionSmoke"));
    const bool bTraining = bSmoke && AuthoredId >= 101 && AuthoredId <= 107;
    if (bTraining) Game->BeginTrainingTest();
    const int32 MissionId = bTraining ? AuthoredId : Mission::RegionalAgentMissionOffset + AuthoredId;
    Mission* Scenario = Catalog->GetMission(MissionId);
    Campaign* Repository = Catalog->GetRepository(MissionId);
    if ((bSmoke && AuthoredId >= 2000) ||
        (AuthoredId == 2203 && FParse::Param(FCommandLine::Get(), TEXT("SSWStoryEndingQA"))))
    {
        const auto* Data = Game->GetSubsystem<UStarshatterGameDataSubsystem>();
        const UDataTable* Stories = Data ? Data->GetStoryMissionsDataTable() : nullptr;
        if (Stories)
            for (const auto& Entry : Stories->GetRowMap())
            {
                const auto& Row = *reinterpret_cast<const FS_CampaignMission*>(Entry.Value);
                if (Row.Id != AuthoredId) continue;
                if (AuthoredId==2206 && LastMileQA::Enabled() && !Row.Element.IsEmpty())
                {
                    // Reuse only the orbital spawn and aircraft from the Solus fixture.
                    FS_CampaignMission Test=Row;
                    Test.Id=Mission::TestFlightId;
                    Test.Event.Reset();
                    Test.Element.SetNum(1);
                    Test.Element[0].Instruction.Reset();
                    Test.Element[0].Navpoint.Reset();
                    // Direct entry bypasses fitting. Fly the campaign space patrol
                    // preset on this isolated exercise without changing the story.
                    Test.Element[0].Loadout.Reset();
                    auto& PatrolLoad = Test.Element[0].Loadout.AddDefaulted_GetRef();
                    PatrolLoad.Ship = -1;
                    PatrolLoad.LoadoutName = TEXT("ACM Medium Range");
                    Test.MissionName=TEXT("Solus / Last Mile");
                    Test.BriefingVoiceOver=Test.Objective=TEXT("Protect the relief courier. Remain within 5 km during unloading.");
                    Test.Sitrep.Reset();
                    auto Exercise=MakeShared<Mission>(Test.Id);
                    if(!Exercise->LoadFromCampaignMissionData(Test))return;
                    Game->TestFlightMission=MoveTemp(Exercise);
                    Scenario=Game->TestFlightMission.Get();
                    break;
                }
                auto Model = MakeShared<Mission>(Row.Id);
                if (Model->LoadFromCampaignMissionData(Row))
                {
                    Model->SetStoryMission(Row.StoryPoints);
                    Game->TestFlightMission = MoveTemp(Model);
                    Scenario = Game->TestFlightMission.Get();
                }
                break;
            }
    }
    if (!Scenario || !Repository)
    {
        UE_LOG(LogTemp, Error, TEXT("[SpaceMissionQA] Authored mission %d is unavailable."), AuthoredId);
        return;
    }

    // Film only the attack. This isolated editor exercise uses a fresh user directory.
    if (FParse::Param(FCommandLine::Get(),TEXT("SSWOrionSalvo")) &&
        FParse::Param(FCommandLine::Get(),TEXT("SSWSalvoFilm")) &&
        FParse::Param(FCommandLine::Get(),TEXT("SSWPerfOrbitalFlightOnly")))
    {
        // Keep the authored mission on disk untouched. Only the isolated film
        // instance removes the fighter raid and its unrelated victory events.
        Scenario->GetEvents().destroy();
        auto& Elements=Scenario->GetElements();
        const bool CVL = FParse::Param(FCommandLine::Get(),TEXT("SSWOrison")) ||
            FParse::Param(FCommandLine::Get(),TEXT("SSWTirVaren"));
        const bool Isolate = CVL && FParse::Param(FCommandLine::Get(),TEXT("SSWIsolateCVL"));
        for (int I=Elements.size()-1; I>=0; --I)
        {
            const auto* E = Elements[I];
            if (E->GetIFF()==(CVL ? 3 : 2) ||
                (Isolate && E->MissionRole()==(int)EMissionType::ESCORT && E->GetCommander().length() && E!=Scenario->GetPlayer()))
                delete Elements.removeIndex(I);
        }
        if (auto* Flight=Scenario->GetPlayer())
        {
            Flight->SetAlert(false);
            Flight->SetCount(1);
        }
        if (auto* Profile=PlayerCharacter::GetCurrentPlayer()) Profile->SetFlyingStart(1);
    }
    Runtime->SetGameMode(EGameMode::PREP);
    Menu->ShowStandaloneMissionDlg(Scenario, Repository);
    if (auto* Briefing = Cast<UMissionBriefingDlg>(Menu->GetCurrentDialog()))
    {
        UE_LOG(LogTemp, Display, TEXT("[SpaceMissionQA] Starting %hs (%d)."), Scenario->GetName(), AuthoredId);
        Briefing->OnCommit();
    }
}

FAutoConsoleCommandWithWorldAndArgs StartSpaceMissionCommand(
    TEXT("SSW.Test.StartLocalSpaceMission"), TEXT("Start an authored orbital assignment in standalone editor play for profiling."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&StartLocalSpaceMission));

// The standalone game measurement excludes the Unreal Editor windows and editor world.
static const FDelegateHandle StandaloneBenchmarkStartup = FCoreDelegates::GetOnPostEngineInit().AddLambda([]
{
    int32 MissionId = 0;
    if (GIsEditor || !FParse::Param(FCommandLine::Get(), TEXT("SSWPerfCapture")) ||
        !FParse::Value(FCommandLine::Get(), TEXT("SSWPerfMission="), MissionId) || MissionId <= 0)
        return;

    double CaptureSeconds = 60.0;
    double WarmupSeconds = 10.0;
    FParse::Value(FCommandLine::Get(), TEXT("SSWPerfSeconds="), CaptureSeconds);
    FParse::Value(FCommandLine::Get(), TEXT("SSWPerfWarmup="), WarmupSeconds);
    const double ExpectedFlightSeconds = FMath::Clamp(CaptureSeconds, 5.0, 600.0) +
        FMath::Clamp(WarmupSeconds, 0.0, 300.0) + 2.0;
    const double Started = FPlatformTime::Seconds();
    FTSTicker::GetCoreTicker().AddTicker(TEXT("SSWStandaloneBenchmark"), 0.5f,
        [MissionId, ExpectedFlightSeconds, Started, FlightStarted = 0.0, bLaunched = false, LastPhase = -1, Sample = 0, bReturning = false, Review = FOrionSalvoReview{}, PaintCamera = TSharedPtr<FFighterPaintView, ESPMode::ThreadSafe>{}](float) mutable
    {
        const double Now = FPlatformTime::Seconds();
        if (bLaunched)
        {
            Sim* Simulation = Sim::GetSim();
            Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
            if (MissionId==2206 && LastMileQA::Enabled() && Simulation &&
                Simulation->GetMission() && Simulation->GetMission()->IsTestFlight())
            {
                static LastMileQA::FRun Run;
                Run.Tick(*Simulation,Pilot);
                if (Run.EndFrames)
                {
                    FPlatformMisc::RequestExitWithStatus(false,Run.EndFrames>0?0:3);
                    return false;
                }
            }
            if (MissionId == 2206 && Pilot && Simulation->GetMission() &&
                Simulation->GetMission()->GetIdentity() == MissionId &&
                FParse::Param(FCommandLine::Get(), TEXT("SSWRelayReview")))
            {
                ++Sample;
                if (Sample == 6 || Sample == 14 || Sample == 26 || Sample % 60 == 0)
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                        FPaths::ProjectSavedDir()/FString::Printf(TEXT("Relay_%04d.png"),Sample)),true,false);
                if (Sample == 28 && Pilot->GetNextNavPoint()) Pilot->SetAutoNav(true);
                if (Sample % 10 == 0)
                {
                    SimElement* Flight = Pilot->GetElement();
                    const auto Complete = [Flight](int Index)
                    {
                        auto* Objective = Flight && Flight->NumObjectives()>Index ? Flight->GetObjective(Index) : nullptr;
                        return Objective && Objective->GetStatus()==INSTRUCTION_STATUS::COMPLETE;
                    };
                    UE_LOG(LogTemp,Display,TEXT("[RelayReview] location=%s speed=%.1f auto=%d reset=%d verified=%d returned=%d complete=%d"),
                        *Pilot->GetLocation().ToString(), Pilot->GetVelocity().Size(),
                        Pilot->IsAutoNavEngaged(), Complete(0), Complete(1), Complete(2), Simulation->IsComplete());
                }
            }
            if (Pilot && (MissionId==64 || MissionId==65) && Pilot->GetRegion() &&
                FParse::Param(FCommandLine::Get(), TEXT("SSWGridReview")))
            {
                static const char* const Subjects[][4] = {
                    {"Marak Vigil 23", "Orion", "Marak Vigil 24", "Antares"},
                    {"Jarnell Sentinel 23", "Dragon", "Jarnell Sentinel 24", "Serpent"}
                };
                // Keep advancing even when the requested ship has already been destroyed.
                const int32 Shot = Sample++ / 90;
                Ship* Subject = Pilot->GetRegion()->FindShip(Subjects[MissionId-64][Shot % 4]);
                if (Subject && Subject->GetNativePresentation())
                {
                    if (!PaintCamera) PaintCamera = FSceneViewExtensions::NewExtension<FFighterPaintView>();
                    PaintCamera->Fighter = Subject->GetNativePresentation();
                    PaintCamera->Angle = Shot / 4;
                    if (Sample % 90 == 45)
                    {
                        FString Directory;
                        if (FParse::Value(FCommandLine::Get(),TEXT("SSWGridOutput="),Directory))
                            FScreenshotRequest::RequestScreenshot(Directory/FString::Printf(TEXT("grid-%04d.png"),Sample),false,false);
                        UE_LOG(LogTemp,Display,TEXT("[GridReview] mission=%d sample=%d subject=%hs"),MissionId,Sample,Subject->GetName());
                    }
                }
            }
            if (Pilot && FParse::Param(FCommandLine::Get(), TEXT("SSWFighterPaintReview")))
            {
                if (!PaintCamera) PaintCamera = FSceneViewExtensions::NewExtension<FFighterPaintView>();
                PaintCamera->Fighter = Pilot->GetNativePresentation();
                PaintCamera->Angle = Sample / 6;
            }
            const bool bGateReview=FParse::Param(FCommandLine::Get(), TEXT("SSWGateCockpitQA"));
            if (Pilot && (bGateReview || FParse::Param(FCommandLine::Get(), TEXT("SSWCarrierReview"))))
            {
                const int32 Phase = int32(Pilot->GetFlightPhase());
                const bool Transition = Phase != LastPhase;
                ++Sample;
                if (!bGateReview && (Transition || Sample % 6 == 0))
                {
                    UE_LOG(LogTemp, Display, TEXT("[CarrierQA] sample=%d phase=%d launch=%d inbound=%d auto=%d location=%s"),
                        Sample,Phase,Simulation->CanRequestPlayerCarrierLaunch(), Pilot->GetInbound()!=nullptr,
                        Pilot->IsAutoLandEngaged(), *Pilot->GetLocation().ToCompactString());
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                        FPaths::ProjectSavedDir()/FString::Printf(TEXT("Carrier_%04d_%d.png"),Sample,Phase)),true,false);
                }
                LastPhase = Phase;
                // This review starts at the boarding ladder, skipping the walk from quarters.
                if (!FlightStarted && Sample > 15 && Pilot->GetCarrier())
                {
                    auto* Orion = Cast<AOrionShipActor>(Pilot->GetCarrier()->GetNativePresentation());
                    auto* Falcon = Cast<AFalconShipActor>(Pilot->GetNativePresentation());
                    if (Orion && Falcon && Orion->IsAwaitingFighterBoarding(*Pilot) &&
                        Orion->TryBoardFighter(*Pilot, Falcon->GetBoardingLadderAnchor().GetLocation()))
                        UE_LOG(LogTemp, Display, TEXT("[CarrierQA] boarded Falcon"));
                }
                if (!FlightStarted && Simulation->CanRequestPlayerCarrierLaunch())
                    Simulation->RequestPlayerCarrierLaunch();
                if (!bGateReview && FlightStarted && Now - FlightStarted > 15. && !bReturning && Pilot->CanRequestAutoLand())
                {
                    bReturning = Pilot->SetAutoLand(true);
                    UE_LOG(LogTemp,Display,TEXT("[CarrierQA] requested return accepted=%d"),bReturning);
                }
            }
            if (FlightStarted == 0.0 && Pilot && Pilot->GetFlightPhase() == EOPSMode::ACTIVE && Pilot->GetRegion())
                FlightStarted = Now;
            if (FlightStarted && FParse::Param(FCommandLine::Get(),TEXT("SSWOrionSalvo")) &&
                (!Pilot || !Review.Run(*Simulation,*Pilot,Now-FlightStarted)))
            {
                UE_LOG(LogTemp,Error,TEXT("[OrionSalvo] Formation unavailable or destroyed"));
                FPlatformMisc::RequestExitWithStatus(false,3);
                return false;
            }
            if (FlightStarted > 0.0 && Now - FlightStarted >= ExpectedFlightSeconds)
            {
                FPlatformMisc::RequestExit(false);
                return false;
            }
        }
        else if (GEngine)
        {
            for (const FWorldContext& Context : GEngine->GetWorldContexts())
            {
                UWorld* World = Context.World();
                if (!World || World->WorldType != EWorldType::Game || !World->HasBegunPlay())
                    continue;
                auto* Game = Cast<USSWGameInstance>(World->GetGameInstance());
                auto* Players = Game ? Game->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
                if (FParse::Param(FCommandLine::Get(), TEXT("SSWCarrierReview")) && ++Sample % 20 == 0)
                {
                    UE_LOG(LogTemp, Display, TEXT("[CarrierQA] waiting for menu, profile loaded=%d"), Players && Players->HasLoaded());
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                        FPaths::ProjectSavedDir()/TEXT("CarrierStartup.png")), true, false);
                }
                if (!Players || !Players->HasLoaded())
                    continue;
                TArray<UUserWidget*> Widgets;
                UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UMenuScreen::StaticClass(), false);
                if (Widgets.IsEmpty())
                    continue;
                auto* Catalog = Game->GetSubsystem<UAgentCatalogSubsystem>();
                const bool bTraining = MissionId >= 101 && MissionId <= 107 &&
                    FParse::Param(FCommandLine::Get(), TEXT("SSWMissionSmoke"));
                const bool bStory = MissionId >= 2000 && FParse::Param(FCommandLine::Get(),TEXT("SSWMissionSmoke"));
                if (bStory)
                {
                    const auto* Data = Game->GetSubsystem<UStarshatterGameDataSubsystem>();
                    if (!Data || !Data->GetStoryMissionsDataTable()) continue;
                }
                if (!Catalog || (!bTraining && !bStory && !Catalog->GetMission(Mission::RegionalAgentMissionOffset + MissionId)))
                    continue;
                StartLocalSpaceMission({FString::FromInt(MissionId)}, World);
                bLaunched = true;
                break;
            }
        }
        // An isolated film run can spend several minutes building its first asset registry.
        // Keep that startup allowance separate from the measured flight duration.
        const double StartupLimit = FParse::Param(FCommandLine::Get(),TEXT("SSWSalvoFilm")) ? 420.0 : 180.0;
        if (Now - Started > FMath::Max(StartupLimit, ExpectedFlightSeconds + 120.0))
        {
            UE_LOG(LogTemp, Error, TEXT("[SpaceMissionQA] Standalone mission %d did not complete the measurement."),
                MissionId);
            FPlatformMisc::RequestExitWithStatus(false, 2);
            return false;
        }
        return true;
    });
});

void ReadMissionSmokeState(const TArray<FString>& Args, UWorld* World)
{
    if (!World || World->WorldType != EWorldType::PIE || World->GetNetMode() != NM_Standalone ||
        !FParse::Param(FCommandLine::Get(), TEXT("SSWMissionSmoke")))
        return;
    Sim* Simulation = Sim::GetSim();
    Mission* Scenario = Simulation ? Simulation->GetMission() : nullptr;
    if (!Scenario || !Simulation->IsActive()) return;
    Ship* Pilot = Simulation->GetPlayerShip();

    if (!Args.IsEmpty() && Args[0] == TEXT("launch") && Simulation->CanRequestPlayerCarrierLaunch())
        Simulation->RequestPlayerCarrierLaunch();

    TSet<FString> Staged;
    for (ListIter<MissionEvent> Event = Simulation->GetEvents(); ++Event;)
        if (Event->Event() == MissionEvent::SPAWN && !Event->IsComplete())
            Staged.Add(UTF8_TO_TCHAR(Event->EventShip().data()));
    TArray<FString> Missing;
    for (ListIter<MissionElement> Authored = Scenario->GetElements(); ++Authored;)
    {
        if (Authored->Count() <= 0 || Authored->IsSquadron() || Authored->IsAlert()) continue;
        FString Name = UTF8_TO_TCHAR(Authored->GetName().data());
        if (Staged.Contains(Name)) continue;
        SimElement* Live = Simulation->FindElement(Authored->GetName().data());
        if (!Live || !Live->GetNumShips()) Missing.Add(MoveTemp(Name));
    }
    UE_LOG(LogTemp, Display,
        TEXT("[MissionSmoke] Id=%d Player=%hs Visual=%d Flight=%d Clock=%.2f Complete=%d Missing=%s"),
        Scenario->GetIdentity(), Pilot ? Pilot->GetName() : "", Pilot && Pilot->GetNativePresentation(),
        Pilot ? static_cast<int32>(Pilot->GetFlightPhase()) : -1, Simulation->MissionClock(),
        Simulation->IsComplete(), *FString::Join(Missing, TEXT("|")));
}

FAutoConsoleCommandWithWorldAndArgs MissionSmokeStateCommand(
    TEXT("SSW.Test.MissionSmokeState"), TEXT("Inspect spawn and live play state in the local mission smoke pass."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&ReadMissionSmokeState));

void RunStoryEndingFixture(const TArray<FString>& Args, UWorld* World)
{
    if (!World || World->WorldType != EWorldType::PIE || World->GetNetMode() != NM_Standalone ||
        !FParse::Param(FCommandLine::Get(), TEXT("SSWStoryEndingQA")) || Args.Num() != 1)
        return;
    Sim* Simulation = Sim::GetSim();
    Mission* Scenario = Simulation ? Simulation->GetMission() : nullptr;
    if (!Scenario || !Simulation->GetPlayerShip() || Scenario->IsComplete())
        return;
    const int32 Id = Scenario->GetIdentity() % Mission::RegionalAgentMissionOffset;
    if (Id == 8 && Args[0] == TEXT("transfer"))
        Simulation->ProcessEventTrigger(MissionEvent::TRIGGER_NAVPT, 0, "Focus", 2);
    else if (Id == 8 && Args[0] == TEXT("intercept"))
        Simulation->ProcessEventTrigger(MissionEvent::TRIGGER_DESTROYED, 0, "Pickup");
    else if (Id == 8 && Args[0] == TEXT("focus"))
        Simulation->ProcessEventTrigger(MissionEvent::TRIGGER_DESTROYED, 0, "Focus");
    else if (Id == 8 && Args[0] == TEXT("escape"))
        Simulation->ProcessEventTrigger(MissionEvent::TRIGGER_JUMP, 0, "Pickup");
    else if (Id == 9 && Args[0] == TEXT("wolves"))
        for (const char* Name : {"Wolf", "Jackal", "Parthan", "Kyren"})
            Simulation->ProcessEventTrigger(MissionEvent::TRIGGER_DESTROYED, 0, Name);
    else if (Scenario->GetIdentity() == 2203 && (Args[0] == TEXT("blockade") || Args[0] == TEXT("archon")))
    {
        SimElement* Target = Simulation->FindElement(Args[0] == TEXT("blockade") ? "Blockade Patrol" : "Archon");
        if (Target)
            for (int Index = 1; Index <= Target->GetNumShips(); ++Index)
                if (Ship* Vessel = Target->GetShip(Index)) Vessel->SetIntegrity(0);
    }
    else if (Args[0] == TEXT("captions"))
    {
        TArray<FRadioHUDLine> Captions;
        RadioView::GetHUDMessages(Captions);
        for (const auto& Caption : Captions)
            UE_LOG(LogTemp, Display, TEXT("[StoryEndingQA] Visible radio caption: %s"), *Caption.Caption);
    }
}

FAutoConsoleCommandWithWorldAndArgs StoryEndingFixtureCommand(
    TEXT("SSW.Test.StoryEndingFixture"), TEXT("Drive authored mission triggers in isolated editor play."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunStoryEndingFixture));
}

#endif
