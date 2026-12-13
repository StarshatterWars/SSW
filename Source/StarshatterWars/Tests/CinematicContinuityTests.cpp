#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "ScopedTestWorldContext.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "PlanetActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Engine/DataTable.h"
#include "StarshatterGameDataSubsystem.h"
#include "StarshatterShipDesignSubsystem.h"
#include "Ship.h"
#include "MissionElement.h"
#include "ShipDesign.h"
#include "FlightDeck.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlanetVisualPhaseTest,"Starshatter.Campaign.Cinematics.VisualRotationPreservesAnchors",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FPlanetVisualPhaseTest::RunTest(const FString&)
{
    const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    auto* World=UWorld::CreateWorld(EWorldType::EditorPreview,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
    FScopedSSWTestWorldContext TestWorldContext1(World);
    if(!TestNotNull(TEXT("Fixture world"),World))return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false);};
    auto* Planet=World->SpawnActor<APlanetActor>();
    if(!TestNotNull(TEXT("Native planet"),Planet))return false;
    Planet->SetActorLocationAndRotation(FVector(100,200,300),FRotator(5,8,11));
    auto* Mesh=Planet->GetPlanetMeshComponent();Mesh->SetRelativeRotation(FRotator(12,17,5));
    const auto RootBefore=Planet->GetActorTransform(),AnchorBefore=Planet->RegionAnchor->GetComponentTransform();
    const FQuat MeshBefore=Mesh->GetRelativeRotation().Quaternion();
    Planet->SetAxialRotationPhaseRadians(PI/2);
    TestFalse(TEXT("Visible sphere rotates"),MeshBefore.Equals(Mesh->GetRelativeRotation().Quaternion(),.0001));
    TestTrue(TEXT("Actor physics frame does not rotate"),RootBefore.Equals(Planet->GetActorTransform(),.0001));
    TestTrue(TEXT("Region and station anchor stays fixed"),AnchorBefore.Equals(Planet->RegionAnchor->GetComponentTransform(),.0001));
    const auto First=Mesh->GetRelativeTransform();
    Planet->SetAxialRotationPhaseRadians(PI/2);
    TestTrue(TEXT("Repeated simulation timestamp is idempotent"),First.Equals(Mesh->GetRelativeTransform(),.0001));
    Planet->SetAxialRotationPhaseRadians(PI/2+2*PI);
    TestTrue(TEXT("Full period wraps without accumulated drift"),First.Equals(Mesh->GetRelativeTransform(),.0001));
    Planet->SetAxialRotationPhaseRadians(std::numeric_limits<double>::quiet_NaN());
    TestTrue(TEXT("Invalid clock phase cannot corrupt transform"),First.Equals(Mesh->GetRelativeTransform(),.0001));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCinematicAuthoredContinuityTest,"Starshatter.Campaign.Cinematics.AuthoredNewsAndRecovery",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FCinematicAuthoredContinuityTest::RunTest(const FString&)
{
    auto* Instance=NewObject<UGameInstance>();auto* Data=NewObject<UStarshatterGameDataSubsystem>(Instance);
    FS_CampaignMission Intro,News;
    if(!TestTrue(TEXT("Intro parses through normal mission ingestion"),Data->ReadLooseMission(FPaths::ProjectContentDir()/TEXT("GameData/Campaigns/01/Scenes/Intro.json"),Intro)) ||
       !TestTrue(TEXT("News parses through normal mission ingestion"),Data->ReadLooseMission(FPaths::ProjectContentDir()/TEXT("GameData/Campaigns/02/Scenes/01-News-Start.json"),News)))return false;
    const auto* Proteus=Intro.Element.FindByPredicate([](const auto& Item){return Item.Name==TEXT("Proteus");});
    if(TestNotNull(TEXT("Intro shuttle retained"),Proteus))
    {
        TestTrue(TEXT("Airborne shuttle cannot be declared carrier inventory"),Proteus->Carrier.IsEmpty());
        TestEqual(TEXT("Airborne shuttle retains its home squadron"),Proteus->Squadron,FString(TEXT("Lifters")));
        MissionElement Flying;Flying.SetCarrier(TCHAR_TO_ANSI(*Proteus->Carrier));Flying.SetSquadron(TCHAR_TO_ANSI(*Proteus->Squadron));
        TestFalse(TEXT("Actual spawn classifier creates a flying shuttle"),Flying.IsSquadron());
        if (TestEqual(TEXT("Proteus flies an offset leg and a recovery handoff"), Proteus->Navpoint.Num(), 2))
        {
            const auto& Turn = Proteus->Navpoint[0];
            const auto& Recover = Proteus->Navpoint[1];
            const FVector Inbound = (Turn.ObjectiveLocation - Proteus->Location).GetSafeNormal();
            const FVector Final = Recover.ObjectiveLocation - Turn.ObjectiveLocation;
            const double LeftTurn = FMath::RadiansToDegrees(FMath::Atan2(
                FVector::CrossProduct(Inbound, Final.GetSafeNormal()).Z, FVector::DotProduct(Inbound, Final.GetSafeNormal())));
            TestTrue(TEXT("The plotted approach turns left 15 degrees"), FMath::IsNearlyEqual(LeftTurn, 15.0, 0.01));
            TestTrue(TEXT("The carrier handoff has four kilometers of straight final"), FMath::IsNearlyEqual(Final.Size(), 4000.0));
            TestEqual(TEXT("The first waypoint leaves recovery clear until final"), Turn.Action, EInstruction::Vector);
            TestEqual(TEXT("The last waypoint hands over to carrier recovery"), Recover.Action, EInstruction::RTB);
        }
    }
    TestTrue(TEXT("The hard-dock call follows actual Proteus recovery"), Intro.Event.ContainsByPredicate([](const auto& Event)
    {
        return Event.EventType == MISSIONEVENT_TYPE::MESSAGE && Event.EventSound == TEXT("Intro-4") &&
            Event.EventTrigger == MISSIONEVENT_TRIGGER::TRIGGER_DOCK && Event.TriggerShip == TEXT("Proteus");
    }));
    const auto* ArchonJump = Intro.Event.FindByPredicate([](const auto& Event)
    { return Event.EventType == MISSIONEVENT_TYPE::JUMP && Event.EventShip == TEXT("Archon"); });
    const auto* GameTitle = Intro.Event.FindByPredicate([](const auto& Event)
    { return Event.EventType == MISSIONEVENT_TYPE::DISPLAY && Event.EventImage == TEXT("StarshatterWars"); });
    if (TestNotNull(TEXT("Archon has a quantum departure cue"), ArchonJump) &&
        TestNotNull(TEXT("The ending has a Starshatter Wars title cue"), GameTitle))
    {
        TestEqual(TEXT("The title is timed from the same real docking event"), GameTitle->EventTrigger, ArchonJump->EventTrigger);
        TestEqual(TEXT("The title follows the carrier jump by three seconds"), GameTitle->EventDelay - ArchonJump->EventDelay, 3);
    }
    for(const auto& Event:Intro.Event)
        if(Event.EventType==MISSIONEVENT_TYPE::JUMP || Event.EventType==MISSIONEVENT_TYPE::END_SCENE)
        {
            TestEqual(TEXT("Departure and completion require real docking"),Event.EventTrigger,MISSIONEVENT_TRIGGER::TRIGGER_DOCK);
            TestEqual(TEXT("Departure tracks the actual shuttle"),Event.TriggerShip,FString(TEXT("Proteus")));
        }
    for (double Time : {52.55, 72.55})
    {
        TestTrue(TEXT("Observatory is the focus of each university shot"), News.Event.ContainsByPredicate([Time](const auto& Event)
            {return Event.EventType == MISSIONEVENT_TYPE::CAMERA && FMath::IsNearlyEqual(Event.EventTime, Time, .001) &&
                Event.EventTarget == TEXT("Tal Vesta Stellar Observatory") && Event.EventParam[0] == 3;}));
        TestTrue(TEXT("The camera orbits the university during the shot"), News.Event.ContainsByPredicate([Time](const auto& Event)
            {return Event.EventType == MISSIONEVENT_TYPE::CAMERA && FMath::IsNearlyEqual(Event.EventTime, Time, .001) &&
                Event.EventParam[0] == 5 && FMath::Abs(Event.EventPoint.X) > .08;}));
    }
    double LastJump = 0;
    for (const TCHAR* Ship : {TEXT("Blockade Runner"), TEXT("Edmonton"), TEXT("Borealis")})
    {
        const auto* Jump = News.Event.FindByPredicate([Ship](const auto& Event)
            {return Event.EventType == MISSIONEVENT_TYPE::JUMP && Event.EventShip == Ship;});
        if (!TestNotNull(FString::Printf(TEXT("%s has a quantum cue"), Ship), Jump))
            continue;
        TestTrue(TEXT("Evacuation jumps are staggered and bound for Janek"),
            Jump->EventTarget == TEXT("Janek") && Jump->EventTime > LastJump + 2.0);
        LastJump = Jump->EventTime;
    }
    for(double Time:{60.50,68.50,72.55,85.50})
        TestTrue(FString::Printf(TEXT("New shot at %.2f replaces stale location title"),Time),News.Event.ContainsByPredicate([Time](const auto& Event)
            {return Event.EventType==MISSIONEVENT_TYPE::DISPLAY && FMath::IsNearlyEqual(Event.EventTime,Time,.001) && !Event.EventMessage.IsEmpty();}));
    {
        FS_CampaignMission ImpactScene;
        if (!TestTrue(TEXT("Blockade runner impacts parse from JSON"), Data->ReadLooseMission(
            FPaths::ProjectContentDir() / TEXT("GameData/Campaigns/02/Scenes/01-News-Start.json"), ImpactScene)))
            return false;
        int32 BlockadeImpacts = 0;
        for (const auto& Event : ImpactScene.Event)
            if (Event.EventType == MISSIONEVENT_TYPE::DAMAGE && Event.EventMessage == TEXT("Hull Impact"))
            {
                ++BlockadeImpacts;
                TestEqual(TEXT("Impact follows the courier hull"), Event.EventShip, FString(TEXT("Blockade Runner")));
                TestTrue(TEXT("The camera-facing hull receives the impact"), FMath::IsNearlyZero(Event.EventPoint.X));
                TestTrue(TEXT("Timed hull cue is cosmetic and precedes the jump"), Event.EventNParams == 2 &&
                    Event.EventParam[0] == 0 && Event.EventParam[1] > 0 && Event.EventTime < 17.3);
            }
        TestEqual(TEXT("Eight blockade runner impacts"), BlockadeImpacts, 8);

        for (const TCHAR* ScenePath : {TEXT("03/Scenes/01-Campaign-Start.json"), TEXT("04/Scenes/01-Campaign-Start.json"),
            TEXT("05/Scenes/01-Operation-Nightfall.json")})
        {
            FS_CampaignMission CombatScene;
            if (!TestTrue(FString::Printf(TEXT("Combat intro parses: %s"), ScenePath), Data->ReadLooseMission(
                FPaths::ProjectContentDir() / TEXT("GameData/Campaigns") / ScenePath, CombatScene)))
                continue;
            int32 Volleys = 0;
            for (const auto& Event : CombatScene.Event)
                if (Event.EventType == MISSIONEVENT_TYPE::FIRE_WEAPON)
                {
                    ++Volleys;
                    const auto* Shooter = CombatScene.Element.FindByPredicate([&](const auto& ShipRow) { return ShipRow.Name == Event.EventShip; });
                    const auto* Target = CombatScene.Element.FindByPredicate([&](const auto& ShipRow) { return ShipRow.Name == Event.EventTarget; });
                    TestTrue(TEXT("Volley has opposing ships in the same region"),
                        Shooter && Target && Shooter->RegionName == Target->RegionName && Shooter->IFFCode != Target->IFFCode);
                }
            TestEqual(TEXT("Combat insert has thirteen scripted volleys"), Volleys, 13);
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAlliancePlumeSizingTest,"Starshatter.Ships.Alliance.MainPlumeVisualScale",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FAlliancePlumeSizingTest::RunTest(const FString&)
{
    auto* Table=NewObject<UDataTable>();
    if(!TestTrue(TEXT("Native JSON ship catalog imports"),UStarshatterShipDesignSubsystem::ImportJsonCatalog(*Table,FPaths::ProjectContentDir()/TEXT("GameData/Ships/ships.json"))))return false;
    for(const TCHAR* Name:{TEXT("Asher"),TEXT("Spectre")})
    {
        const auto* Row=Table->FindRow<FShipDesign>(FName(Name),TEXT("Plume regression"));
        if(!TestNotNull(TEXT("Alliance design"),Row))continue;
        TestEqual(TEXT("Four main engine ports retained"),Row->Drive.Num()?Row->Drive[0].Ports.Num():0,4);
        if(Row->Drive.IsEmpty())continue;
        TestEqual(TEXT("Legacy drive scale unchanged"),double(Row->Drive[0].DriveScale),4.0);
        for(const auto& Port:Row->Drive[0].Ports)
        {
            TestTrue(TEXT("Main flare uses bounded proven carrier visual scale"),FMath::IsNearlyEqual(double(Port.FlareScale),1.15,.0001));
            TestTrue(TEXT("Main trail uses bounded proven carrier visual scale"),FMath::IsNearlyEqual(double(Port.TrailScale),1.15,.0001));
        }
    }
    return true;
}
// Exercises the real clearance/capture/docking state machine. The complete
// cinematic intercept remains a separate playback check, rather than faking an
// approach here or forcing DOCKED to make the test pass.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCinematicShuttleDockLifecycleTest,"Starshatter.Campaign.Cinematics.ShuttleDockLifecycle",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FCinematicShuttleDockLifecycleTest::RunTest(const FString&)
{

    ShipDesign CarrierDesign,ShuttleDesign;
    CarrierDesign.type=static_cast<int>(CLASSIFICATION::CARRIER);
    ShuttleDesign.type=static_cast<int>(CLASSIFICATION::LCA);
    CarrierDesign.integrity=1000;ShuttleDesign.integrity=1000;
    Ship Carrier("Archon","",&CarrierDesign,1,0,nullptr,false);
    Ship Shuttle("Proteus","",&ShuttleDesign,1,0,nullptr,false);
    FlightDeck Deck;Deck.SetRecoveryDeck();Deck.SetCarrier(&Carrier);
    Deck.AddSlot(FVector::ZeroVector,static_cast<uint32>(CLASSIFICATION::LCA));
    auto* Inbound=new InboundSlot(&Shuttle,&Deck,0,1);Deck.Inbound(Inbound);
    Inbound->Clear(false);
    TestFalse(TEXT("Shuttle cannot hard dock without landing clearance"),Deck.Dock(&Shuttle));
    Inbound->Clear();
    if(!TestTrue(TEXT("Cleared shuttle is captured through normal deck docking"),Deck.Dock(&Shuttle)))return false;
    TestEqual(TEXT("Capture starts physical docking sequence"),Shuttle.GetFlightPhase(),EOPSMode::DOCKING);
    TestTrue(TEXT("Capture binds actual carrier"),Shuttle.GetCarrier()==&Carrier);
    Deck.ExecFrame(6);Deck.ExecFrame(.01);
    TestEqual(TEXT("Deck completes real hard docking without forced state"),Shuttle.GetFlightPhase(),EOPSMode::DOCKED);
    return true;
}
#endif
