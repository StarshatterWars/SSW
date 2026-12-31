#if WITH_DEV_AUTOMATION_TESTS

#include "AgentAI.h"
#include "TrainingReplay.h"
#include "FreeFlightAssignment.h"
#include "StandaloneMissionCatalog.h"
#include "TrainingTestRules.h"
#include "AgentCatalogSubsystem.h"
#include "StarshatterGameDataSubsystem.h"
#include "PlayerCharacter.h"
#include "Engine/GameInstance.h"
#include "Misc/ScopeExit.h"
#include "ShipDesignRegistry.h"
#include "StarshatterWeaponDesignSubsystem.h"
#include "WeaponDesignRegistry.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Mission.h"
#include "MentorCircuit.h"
#include "FlightDeck.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "StarshatterShipDesignSubsystem.h"
#include "MissionElement.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentAssignmentTest, "Starshatter.Mission.AgentAssignment",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAgentAssignmentTest::RunTest(const FString&)
{
    AgentAI Agent;
    const FName Pilot(TEXT("Cadet")), OtherPilot(TEXT("Another Cadet"));
    const FName QueuePilot(TEXT("Queue capacity pilot"));
    for (const int32 Id : {800, 801, 802, 803, 804})
    {
        const int32 OfferIds[] = {Id};
        TestNotNull(TEXT("A queue slot can be offered a mission"), Agent.Request(QueuePilot, OfferIds));
        TestTrue(TEXT("Each of the five queue slots accepts a mission"), Agent.Accept(QueuePilot, Id));
    }
    const int32 Sixth[] = {805};
    TestNotNull(TEXT("A full queue can still review offers"), Agent.Request(QueuePilot, Sixth));
    TestFalse(TEXT("A sixth mission cannot be queued"), Agent.Accept(QueuePilot, Sixth[0]));
    TestTrue(TEXT("Declining an assignment frees a slot"), Agent.Decline(QueuePilot, 804));
    TestTrue(TEXT("The pending offer can use the freed slot"), Agent.Accept(QueuePilot, Sixth[0]));
    const int32 Eligible[] = {103, 101, 102};
    const auto* Offer = Agent.Request(Pilot, Eligible);
    if (!TestNotNull(TEXT("Eligible pilot receives an offer"), Offer)) return false;
    TestEqual(TEXT("Officer offers the first eligible lesson"), Offer->MissionId, 101);
    TestFalse(TEXT("A different pilot cannot accept this offer"), Agent.Accept(OtherPilot, 101));
    TestFalse(TEXT("An unaccepted offer cannot start"), Agent.Start(Pilot, 101));
    TestTrue(TEXT("Pilot accepts the offer"), Agent.Accept(Pilot, 101));
    TestFalse(TEXT("An unrelated mission does not start the assignment"), Agent.Start(Pilot, 102));
    TestTrue(TEXT("The simulation starts the assigned mission"), Agent.Start(Pilot, 101));
    Agent.Interrupt(Pilot, 101);
    TestTrue(TEXT("Interrupted mission can be relaunched"), Agent.Start(Pilot, 101));
    TestTrue(TEXT("Debrief resolves the assignment"), Agent.Resolve(Pilot, 101, true));
    TestFalse(TEXT("Duplicate debrief cannot resolve it again"), Agent.Resolve(Pilot, 101, true));
    TestTrue(TEXT("Completed training can be queued as a test replay"),Agent.QueueTestReplay(Pilot,101,TEXT("JanekFlightTraining")));
    TestTrue(TEXT("Replay queue is explicitly marked"),Agent.GetQueue(Pilot)[0].bTestReplay);
    TestFalse(TEXT("An occupied queue prevents a duplicate replay"),Agent.QueueTestReplay(Pilot,101,TEXT("JanekFlightTraining")));
    AgentAI RestoredReplay;
    TestTrue(TEXT("Test replay journal round trips"),RestoredReplay.RestoreJournal(Agent.SaveJournal()));
    TestTrue(TEXT("Restored replay retains no-reward marker"),RestoredReplay.GetQueue(Pilot)[0].bTestReplay);
    TestTrue(TEXT("Replay starts"),Agent.Start(Pilot,101));
    TestTrue(TEXT("Failed replay resolves without undoing previous success"),Agent.Resolve(Pilot,101,false));
    TestTrue(TEXT("Previous training completion is retained"),Agent.IsCompleted(Pilot,101));
    TestFalse(TEXT("Uncompleted lessons cannot be replayed"),Agent.QueueTestReplay(Pilot,102,TEXT("JanekFlightTraining")));
    const int32 Remaining[] = {102, 103};
    const auto* Next = Agent.Request(Pilot, Remaining);
    if (!TestNotNull(TEXT("Officer offers the next eligible lesson"), Next)) return false;
    TestEqual(TEXT("Completed lesson is left out of the next roster"), Next->MissionId, 102);
    TestTrue(TEXT("Pilot declines a pending offer"), Agent.Decline(Pilot, 102));
    const auto* Alternate = Agent.Request(Pilot, Remaining);
    if (!TestNotNull(TEXT("Officer can offer another lesson"), Alternate)) return false;
    TestEqual(TEXT("Declined lesson is skipped"), Alternate->MissionId, 103);
    TestTrue(TEXT("A second lesson can be queued without starting the first"), Agent.Accept(Pilot, 103));
    const int32 MoreEligible[] = {103, 104};
    const auto* FurtherOffer = Agent.Request(Pilot, MoreEligible);
    if (!TestNotNull(TEXT("An occupied queue still allows a separate offer"), FurtherOffer)) return false;
    TestEqual(TEXT("A queued lesson is not offered twice"), FurtherOffer->MissionId, 104);
    TestTrue(TEXT("Accept appends the new lesson"), Agent.Accept(Pilot, 104));
    TestEqual(TEXT("Two accepted lessons are visible in the queue"), Agent.GetQueue(Pilot).Num(), 2);
    TestFalse(TEXT("A later lesson cannot start ahead of the queue"), Agent.Start(Pilot, 104));
    TestTrue(TEXT("The head lesson starts"), Agent.Start(Pilot, 103));
    TestTrue(TEXT("Completing the head advances the queue"), Agent.Resolve(Pilot, 103, true));
    TestTrue(TEXT("The next lesson can now start"), Agent.Start(Pilot, 104));

    const FName Local(TEXT("Local")), Regional(TEXT("Regional"));
    const int32 LocalMissions[] = {105};
    const int32 RegionalMissions[] = {910008};
    TestNotNull(TEXT("Local offer is available"), Agent.Request(Pilot, LocalMissions, Local));
    TestNotNull(TEXT("Regional offer is available"), Agent.Request(Pilot, RegionalMissions, Regional));
    TestNotNull(TEXT("Requesting another agent preserves the first offer"), Agent.FindOffer(Pilot, Local));
    TestTrue(TEXT("Accepting the regional offer queues it"), Agent.Accept(Pilot, 910008));
    TestEqual(TEXT("The queue keeps the issuing agent"), Agent.GetQueue(Pilot).Last().Issuer, Regional);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFreeFlightStartTest, "Starshatter.Mission.FreeFlightStart",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFreeFlightStartTest::RunTest(const FString&)
{
    auto* Data = NewObject<UStarshatterGameDataSubsystem>(NewObject<UGameInstance>());
    FS_CampaignMission Definition;
    const FString Path = FPaths::ProjectContentDir() / TEXT("GameData/Campaigns/01/Scenes/FreeFlight.json");
    if (!TestTrue(TEXT("Free Mode has a staged mission definition"), Data->ReadLooseMission(Path, Definition)))
        return false;

    auto* Ships = NewObject<UDataTable>();
    if (!TestTrue(TEXT("Load the runtime ship catalog"),UStarshatterShipDesignSubsystem::ImportJsonCatalog(
        *Ships,FPaths::ProjectContentDir()/TEXT("GameData/Ships/ships.json")))) return false;
    const bool bNeedsWeaponRegistry = WeaponDesignRegistry::GetAll().IsEmpty();
    const bool bNeedsShipRegistry = ShipDesignRegistry::GetAll().IsEmpty();
    ON_SCOPE_EXIT
    {
        if (bNeedsShipRegistry) ShipDesignRegistry::Clear();
        if (bNeedsWeaponRegistry) WeaponDesignRegistry::Clear();
    };
    if (bNeedsWeaponRegistry)
    {
        auto* Weapons = NewObject<UStarshatterWeaponDesignSubsystem>(NewObject<UGameInstance>());
        Weapons->LoadWeaponDesigns();
        if (!TestNotNull(TEXT("Runtime JSON catalog supplies carrier weapons"), WeaponDesignRegistry::Find(FName(TEXT("Vanguard")))))
            return false;
    }

    const TSet<FName> FreeFlightDesigns = {
        TEXT("Varkesh"), TEXT("Raptor"), TEXT("Dantari Raptor"), TEXT("Mentor"), TEXT("Orion"), TEXT("Falcon"), TEXT("Station1"), TEXT("Mining Station"),
        TEXT("Asteroid Base"), TEXT("Processing Facility"), TEXT("Courageous"), TEXT("Asher"), TEXT("Broadsword"), TEXT("Tiger")
    };
    if (bNeedsShipRegistry)
        Ships->ForeachRow<FShipDesign>(TEXT("Free Mode test"),
            [&FreeFlightDesigns](FName Name, const FShipDesign& Row)
            {
                const FName Design = Row.ShipName.IsEmpty() ? Name : FName(*Row.ShipName);
                if (FreeFlightDesigns.Contains(Design)) ShipDesignRegistry::RegisterDesign(Design, Row);
            });

    Mission Model(Mission::FreeFlightId);
    if (!TestTrue(TEXT("Free Mode definition passes the mission parser"), Model.LoadFromCampaignMissionData(Definition)))
        return false;
    const auto* Pilot = Model.GetPlayer();
    if (!TestNotNull(TEXT("Free Mode has a player"), Pilot)) return false;
    TestTrue(TEXT("Free Mode is distinct from the training missions"), Model.IsFreeFlight());
    TestEqual(TEXT("Pilot starts in Janek orbit"), FString(UTF8_TO_TCHAR(Model.GetRegion())), FString(TEXT("Janek")));
    TestEqual(TEXT("Pilot starts in the Janus system"), FString(UTF8_TO_TCHAR(Model.GetSystem())), FString(TEXT("Janus")));
    TestTrue(TEXT("Pilot starts on a carrier deck with flying start enabled or disabled"), Pilot->IsAlert());
    const auto* Squadron = Model.FindElement(Pilot->GetSquadron());
    if (!TestNotNull(TEXT("The player's squadron is aboard a carrier"), Squadron)) return false;
    TestEqual(TEXT("Free Flight preserves Archon"), FString(UTF8_TO_TCHAR(Squadron->GetCarrier().data())), FString(TEXT("Archon")));
    TestTrue(TEXT("Orion mode has its own scene and no training events"), Definition.Scene == TEXT("FreeFlight") && Model.GetEvents().isEmpty());
    FS_CampaignMission Practice;
    if (!TestTrue(TEXT("Read T2 after T1"), Data->ReadLooseMission(
        FPaths::ProjectContentDir()/TEXT("GameData/Campaigns/01/Scenes/T2.json"),Practice))) return false;
    Mission Drill(MentorCircuit::MissionId);
    if (!TestTrue(TEXT("Parse T2"),Drill.LoadFromCampaignMissionData(Practice))) return false;
    TestTrue(TEXT("T2 has its own debrief"),!Drill.IsFreeFlight() && Drill.GetIdentity()==MentorCircuit::MissionId);
    const auto* Student=Drill.GetPlayer();
    if (!TestNotNull(TEXT("T2 student"),Student)) return false;
    const auto* Unit=Drill.FindElement(Student->GetSquadron());
    if (!TestNotNull(TEXT("Practice squadron"),Unit)) return false;
    TestTrue(TEXT("Student launches aboard Mentor"),Student->IsAlert() && Unit->GetCarrier()=="Mentor");
    TestNotNull(TEXT("Mentor is present"),Drill.FindElement("Mentor"));
    FS_CampaignMission Marakan;
    if (!TestTrue(TEXT("Read Marakan practice"), Data->ReadLooseMission(
        FPaths::ProjectContentDir()/TEXT("GameData/Campaigns/Training/Marakan/Scenes/T2.json"),Marakan))) return false;
    Mission Other(MentorCircuit::MissionId);
    if (!TestTrue(TEXT("Parse Marakan sortie"),Other.LoadFromCampaignMissionData(Marakan))) return false;
    TestTrue(TEXT("Marakan flight school"),Other.GetPlayer() && Other.FindElement("Varkesh") &&
        FString(UTF8_TO_TCHAR(Other.GetRegion()))==TEXT("Garden"));
    FS_CampaignMission TestDefinition;
    if (!TestTrue(TEXT("Test Mission has its own staged definition"), Data->ReadLooseMission(
        FPaths::ProjectContentDir() / TEXT("GameData/Tests/JanekTest.json"), TestDefinition))) return false;
    Mission TestModel(Mission::TestFlightId);
    if (!TestTrue(TEXT("Test scene passes the mission parser"), TestModel.LoadFromCampaignMissionData(TestDefinition))) return false;
    TestTrue(TEXT("Test scene is distinct from real training"), TestModel.IsTestFlight() && TestModel.IsFreeFlight());
    TestNotNull(TEXT("Test scene has the player fighter"), TestModel.GetPlayer());
    TestEqual(TEXT("Only carrier, squadron provisioning and player are authored"), TestModel.GetElements().size(), 3);
    TestTrue(TEXT("Test environment has its own scene and no instructor events"), TestDefinition.Scene == TEXT("JanekTest") && TestModel.GetEvents().isEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrainerParkingTest,"Starshatter.Mission.TrainerParking",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FTrainerParkingTest::RunTest(const FString&)
{
    for (int Lane=0;Lane<4;++Lane)
    {
        const double Scale=Lane>=2 ? 2. : 1.;
        const double Side=Lane%2 ? -1. : 1.;
        const char* Name=Lane>=2 ? "Varkesh" : "Mentor";
        ShipDesign Trainer;
        FCStringAnsi::Strncpy(Trainer.name,Name,UE_ARRAY_COUNT(Trainer.name));
        Trainer.type=static_cast<int>(CLASSIFICATION::CARRIER);
        Trainer.integrity=1000.f;
        Trainer.scale=1.f;
        ShipDesign Craft;
        Craft.type=static_cast<int>(CLASSIFICATION::FIGHTER);
        Craft.integrity=100.f;
        Craft.scale=1.f;
        Ship Hull(Name,"",&Trainer,1,0,nullptr,false);
        Ship Pilot("Student","",&Craft,1,0,nullptr,false);
        FlightDeck In;
        In.SetCarrier(&Hull);
        In.SetRecoveryDeck();
        In.SetIndex(2+Lane%2);
        const FVector Target(Side*32.*Scale,Lane>=2 ? 15. : 4.,-30.*Scale);
        In.SetStartPoint(Target-FVector(0.,0.,1670.));
        In.SetEndPoint(Target);
        In.AddSlot(Target,static_cast<uint32>(CLASSIFICATION::FIGHTER));
        In.Orient(&Hull);
        Pilot.MoveTo(In.EndPoint());
        Pilot.SetFlightPhase(EOPSMode::ACTIVE);
        auto* Clearance=new InboundSlot(&Pilot,&In,0,0);
        In.Inbound(Clearance);
        Clearance->Clear();
        if (!TestTrue(TEXT("Accept cleared student"),In.Dock(&Pilot))) return false;
        TestTrue(TEXT("Hold debrief during taxi"),In.IsRecoveryTransferring(&Pilot));
        for(int Tick=0;Tick<1000 && Pilot.GetFlightPhase()==EOPSMode::DOCKING;++Tick) In.ExecFrame(.05);
        const FVector Bay=In.EndPoint()+Hull.GetCam().vpn()*(117.*Scale)+Hull.GetCam().vrt()*(74.*Scale*Side);
        TestTrue(TEXT("Park in assigned bay"),Pilot.GetLocation().Equals(Bay,.05));
        TestTrue(TEXT("Release after parking"),Pilot.GetFlightPhase()==EOPSMode::DOCKED && !In.GetShip(0));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentCatalogTest, "Starshatter.Mission.AgentCatalog",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAgentCatalogTest::RunTest(const FString&)
{
    auto* Catalog = NewObject<UAgentCatalogSubsystem>(NewObject<UGameInstance>());
    Catalog->LoadCatalog();
    const auto& Records = Catalog->GetCatalog();
    auto ForEachAgent = [&Records](const TCHAR*, TFunctionRef<void(FName, const FS_AgentCatalogRow&)> Visit)
    { for (const auto& Pair : Records) Visit(Pair.Key, Pair.Value); };
    TestTrue(TEXT("At least forty direct JSON agent records"), Records.Num() >= 40);
    TSet<FString> Systems;
    TSet<int32> Levels;
    for (const auto& Pair : Records)
    {
        Systems.Add(Pair.Value.System);
        Levels.Add(Pair.Value.Level);
        if(!Pair.Value.CampaignIds.IsEmpty() || Pair.Key.ToString().Contains(TEXT("Campaign")) || Pair.Key.ToString().Contains(TEXT("Story")))
            TestEqual(TEXT("Campaign and faction-story officers are level 1"),Pair.Value.Level,1);
    }
    TestTrue(TEXT("Agents are distributed across at least twenty systems"), Systems.Num() >= 20);
    TestEqual(TEXT("All five levels are represented"), Levels.Num(), 5);
    const auto* AdvancedStory=Catalog->FindAgent(TEXT("MarakanCampaign4Officer219"));
    if(TestNotNull(TEXT("Campaign 4 officer remains available"),AdvancedStory))
        TestEqual(TEXT("Agent level does not remove the existing mission rank gate"),AdvancedStory->MinimumRank,2);

    PlayerCharacter Pilot;
    auto* PreviousPilot = PlayerCharacter::GetCurrentPlayer();
    ON_SCOPE_EXIT { PlayerCharacter::SetCurrentPlayer(PreviousPilot); };
    PlayerCharacter::SetCurrentPlayer(&Pilot);
    Pilot.SetEmpire(EEMPIRE_NAME::Terellian);
    const FName AlliancePilotKey = AgentAI::PilotKey(Pilot);
    TestTrue(TEXT("Alliance pilots can contact Alliance training"), Catalog->CanContact(TEXT("JanekFlightTraining")));
    TestFalse(TEXT("Alliance pilots cannot contact Marakan agents"), Catalog->CanContact(TEXT("MarakCommand")));
    TestFalse(TEXT("Alliance pilots cannot contact Dantari agents"), Catalog->CanContact(TEXT("FoothillCommand")));
    Pilot.SetEmpire(EEMPIRE_NAME::Marakan);
    TestFalse(TEXT("Senior Marakan command is locked to a low-rank pilot"), Catalog->CanContact(TEXT("MarakCommand")));
    const auto* MarakCommand = Catalog->FindAgent(TEXT("MarakCommand"));
    if (!TestNotNull(TEXT("Senior Marakan command exists"), MarakCommand)) return false;
    const FName MarakSystem(*MarakCommand->System);
    TestTrue(TEXT("Locked officers remain discoverable"), Catalog->GetSystemAgents(MarakSystem).Contains(TEXT("MarakCommand")));
    TestFalse(TEXT("Level 1 excludes senior officers"), Catalog->GetSystemAgents(MarakSystem, 1).Contains(TEXT("MarakCommand")));
    Pilot.SetRank(Catalog->GetRequiredRank(TEXT("MarakCommand")));
    TestTrue(TEXT("Marakan pilots can contact Marakan agents"), Catalog->CanContact(TEXT("MarakCommand")));
    TestFalse(TEXT("Marakan pilots cannot contact Alliance training"), Catalog->CanContact(TEXT("JanekFlightTraining")));
    TestNotEqual(TEXT("Changing faction cannot reuse the old queue"), AgentAI::PilotKey(Pilot), AlliancePilotKey);
    Pilot.SetEmpire(EEMPIRE_NAME::Dantari);
    TestTrue(TEXT("Dantari pilots can contact Dantari agents"), Catalog->CanContact(TEXT("FoothillCommand")));
    TestFalse(TEXT("Dantari pilots cannot contact Marakan agents"), Catalog->CanContact(TEXT("MarakCommand")));
    Pilot.SetRank(0);
    Pilot.SetEmpire(EEMPIRE_NAME::Terellian);
    constexpr int32 LevelTwoRank = 1;
    const FName Liaison(TEXT("TelmeraLiaison"));
    const FName Solus(TEXT("Solus"));
    TestEqual(TEXT("Level 2 adds an Ensign floor"), Catalog->GetRequiredRank(Liaison), LevelTwoRank);
    TestTrue(TEXT("Level 2 includes the Solus liaison"), Catalog->GetSystemAgents(Solus, 2).Contains(Liaison));
    TestFalse(TEXT("Level 3 excludes the Solus liaison"), Catalog->GetSystemAgents(Solus, 3).Contains(Liaison));
    TestTrue(TEXT("Directory filtering retains systems with a locked match"),
        Catalog->GetDirectorySystems(Solus, {}, EAgentDirectoryScope::SameSystem, 2).Contains(Solus));
    TestFalse(TEXT("Cadets cannot contact Level 2 agents"), Catalog->CanContact(Liaison));
    Pilot.SetRank(LevelTwoRank);
    TestTrue(TEXT("Promotion unlocks Level 2 contact"), Catalog->CanContact(Liaison));
    Pilot.SetRank(0);
    auto* Scenarios = LoadObject<UDataTable>(nullptr, TEXT("/Game/Game/DT_SingleMissions.DT_SingleMissions"));
    if (!TestNotNull(TEXT("Standalone scenarios are available"), Scenarios)) return false;

    TSet<int32> RoutedMissions;
    ForEachAgent(TEXT("Collect agent routing"),[&RoutedMissions](FName,const FS_AgentCatalogRow& Row)
    { if(Row.Class!=EAgentClass::Training) for(int32 Id:Row.MissionIds)RoutedMissions.Add(Id); });
    Scenarios->ForeachRow<FS_CampaignMission>(TEXT("No orphan singles"),[this,&RoutedMissions](FName,const FS_CampaignMission& Row)
    {
        // Open Passage is a standalone scenario without an issuing officer.
        if (Row.Id!=61) TestTrue(FString::Printf(TEXT("Mission %d has a local officer"),Row.Id),RoutedMissions.Contains(Row.Id));
    });
    const auto* Instructor=Catalog->FindAgent(TEXT("JanekFlightTraining"));
    TestTrue(TEXT("Same instructor introduces all eight lessons"),Instructor && Instructor->MissionIds.Num()==8 && Instructor->MissionIds.Contains(107));
    TArray<FS_CampaignMissionList> NativeList;TArray<FS_CampaignMission> NativeScenarios;FString NativeError;
    if(!TestTrue(TEXT("Native scenario catalog"),StandaloneMissionCatalog::Load(FPaths::ProjectContentDir()/TEXT("GameData/Missions"),NativeList,NativeScenarios,NativeError)))return false;
    TestEqual(TEXT("Cooked and native scenario counts"),Scenarios->GetRowMap().Num(),NativeScenarios.Num());
    ForEachAgent(TEXT("Verify regional agent postings"),
        [this, &NativeScenarios](FName Key, const FS_AgentCatalogRow& Agent)
        {
            if (Agent.Class == EAgentClass::Training)
            {
                const FString Carrier=Agent.Empire==EEMPIRE_NAME::Terellian?TEXT("Mentor"):TEXT("Varkesh");
                TestEqual(TEXT("Training officer is aboard the assigned training carrier"), Agent.Station, Carrier);
                return;
            }
            for (const int32 Id : Agent.MissionIds)
            {
                if (Id == FreeFlightAssignment::Id)
                {
                    TestTrue(TEXT("Flight clearance belongs to a security dispatcher with the Ensign gate"),
                        Agent.Class == EAgentClass::Security && Agent.MinimumRank >= UAwardInfoRegistry::RankFromName(TEXT("Ensign")));
                    TestFalse(TEXT("Free Flight is not permitted during training"), FreeFlightAssignment::Unlocked(Agent.MinimumRank, true));
                    continue;
                }
                bool bHasMission = false;
                for(const auto& Scenario:NativeScenarios)
                    bHasMission |= Scenario.Id == Id && Scenario.StoryCampaignId <= 0 && Scenario.MissionSystem.Equals(Agent.System,ESearchCase::IgnoreCase);
                TestTrue(FString::Printf(TEXT("%s has approved mission %d in its posting"), *Key.ToString(), Id), bHasMission);
            }
        });
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentLocalSortieTest, "Starshatter.Mission.LocalAgentSorties",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAgentLocalSortieTest::RunTest(const FString&)
{
    auto* Scenarios=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_SingleMissions.DT_SingleMissions"));
    auto* Ships=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_ShipDesign.DT_ShipDesign"));
    if(!TestNotNull(TEXT("Local scenarios"),Scenarios)||!TestNotNull(TEXT("Hull designs"),Ships))return false;
    const bool bPopulateShips=ShipDesignRegistry::GetAll().IsEmpty();
    const bool bPopulateWeapons=WeaponDesignRegistry::GetAll().IsEmpty();
    ON_SCOPE_EXIT {if(bPopulateShips)ShipDesignRegistry::Clear();if(bPopulateWeapons)WeaponDesignRegistry::Clear();};
    if(bPopulateWeapons)NewObject<UStarshatterWeaponDesignSubsystem>(NewObject<UGameInstance>())->LoadWeaponDesigns();
    if(bPopulateShips)Ships->ForeachRow<FShipDesign>(TEXT("Sortie hulls"),[](FName Key,const FShipDesign& Row)
    { ShipDesignRegistry::RegisterDesign(Row.ShipName.IsEmpty()?Key:FName(*Row.ShipName),Row); });
    int32 Count=0;
    Scenarios->ForeachRow<FS_CampaignMission>(TEXT("Load local sorties"),[this,&Count](FName,const FS_CampaignMission& Row)
    {
        if(Row.Id<11 || (Row.Id>40 && Row.Id!=62 && Row.Id!=63))return;
        Mission Model(Mission::RegionalAgentMissionOffset+Row.Id);
        TestTrue(FString::Printf(TEXT("Sortie %d provisions successfully"),Row.Id),Model.LoadFromCampaignMissionData(Row));
        TestNotNull(TEXT("Player fighter is provisioned"),Model.GetPlayer());
        TestTrue(TEXT("Sortie has friendly and hostile elements"),Model.GetElements().size()>=4);
        TestTrue(TEXT("Sortie has objective update events"),!Model.GetEvents().isEmpty());
        if ((Row.Id==62 || Row.Id==63) && Model.GetPlayer())
        {
            const char* Home=Row.Id==62 ? "Orison" : "Tir Varen";
            const auto* Wing=Model.FindElement(Model.GetPlayer()->GetSquadron());
            const auto* Carrier=Model.FindElement(Home);
            TestTrue(TEXT("Optional CVL assignment"),Row.StoryCampaignId==0 && Row.StoryPoints==0);
            TestTrue(TEXT("Pilot recovers to local CVL"),Wing && Wing->IsSquadron() && Wing->GetCarrier()==Home &&
                Carrier && Carrier->IsCarrier() && Carrier->GetIFF()==Model.GetPlayer()->GetIFF());
            TestNull(TEXT("No Orion fallback"),Model.FindElement("Orion"));
            int32 ScreenCount=0;
            for (int I=0;I<Model.GetElements().size();++I)
            {
                const auto* Escort=Model.GetElements()[I];
                if (Escort->GetCommander()==Home && Escort->MissionRole()==int(EMissionType::ESCORT) && Escort!=Model.GetPlayer())
                {
                    TestTrue(TEXT("Escort belongs to home navy"),Carrier && Escort->GetIFF()==Carrier->GetIFF());
                    ++ScreenCount;
                }
            }
            TestEqual(TEXT("Three commissioned escorts"),ScreenCount,3);
        }
        ++Count;
    });
    TestEqual(TEXT("Thirty local sorties and both CVL assignments validated"),Count,32);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrainingCareerReplayTest,"Starshatter.Agents.CareerTrainingReplay",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FTrainingCareerReplayTest::RunTest(const FString&)
{
    AgentAI Agent;const FName Pilot(TEXT("Replay career")),Issuer(TEXT("JanekFlightTraining"));
    const int32 Lessons[]={104};
    TestNotNull(TEXT("Next lesson offered"),Agent.Request(Pilot,Lessons,Issuer,false,[](int32 Id){return Id<=103;}));
    TestTrue(TEXT("Next lesson accepted"),Agent.Accept(Pilot,104,[](int32 Id){return Id<=103;}));
    TestTrue(TEXT("Current lesson started"),Agent.Start(Pilot,104));
    auto History=[](int32 Id){return Id==103;};
    TestFalse(TEXT("Active lesson cannot be suspended without docking authorization"),Agent.QueueTestReplay(Pilot,103,Issuer,History));
    TestTrue(TEXT("Completed T3 in pilot history can replay while docked"),Agent.QueueTestReplay(Pilot,103,Issuer,History,true));
    auto Queue=Agent.GetQueue(Pilot);
    TestEqual(TEXT("Unfinished T4 is preserved"),Queue.Num(),2);
    TestTrue(TEXT("Replay is recognised for reward suppression"),TrainingReplay::Matches(Queue,103));
    TestFalse(TEXT("A different mission cannot inherit replay suppression"),TrainingReplay::Matches(Queue,104));
    TestTrue(TEXT("T3 replay starts"),Agent.Start(Pilot,103));
    TestTrue(TEXT("T3 replay resolves"),Agent.Resolve(Pilot,103,true));
    TestFalse(TEXT("Replay does not add progression to the journal"),Agent.IsCompleted(Pilot,103));
    Queue=Agent.GetQueue(Pilot);
    TestEqual(TEXT("T4 returns to the front"),Queue[0].MissionId,104);
    TestTrue(TEXT("T4 can be started again"),Agent.Start(Pilot,104));
    TestFalse(TEXT("Uncompleted T2 cannot be replayed"),Agent.QueueTestReplay(Pilot,102,Issuer,History,true));

    AgentAI Career;
    const int32 OtherOrders[] = {910008};
    TestNotNull(TEXT("Career offer available"), Career.Request(Pilot, OtherOrders, Issuer));
    TestTrue(TEXT("Career offer accepted"), Career.Accept(Pilot, OtherOrders[0]));
    const FName FlightOps(TEXT("OrionFlightOperations"));
    TestTrue(TEXT("Free Flight queues behind existing orders without a random offer"),
        Career.QueueFreeFlight(Pilot, FlightOps));
    TestFalse(TEXT("Free Flight cannot be queued twice"), Career.QueueFreeFlight(Pilot, FlightOps));
    TestFalse(TEXT("Free Flight cannot jump the queue"), Career.Start(Pilot, FreeFlightAssignment::Id));
    TestTrue(TEXT("Docked replay can run ahead of accepted assignments"),
        Career.QueueTestReplay(Pilot, 103, Issuer, History, true));
    TestTrue(TEXT("The replay launches"), Career.Start(Pilot, 103));
    TestTrue(TEXT("The replay resolves"), Career.Resolve(Pilot, 103, true));
    const auto CareerQueue = Career.GetQueue(Pilot);
    if (!TestEqual(TEXT("Both accepted orders are preserved"), CareerQueue.Num(), 2))
        return false;
    TestEqual(TEXT("Career mission returns to the front"), CareerQueue[0].MissionId, OtherOrders[0]);
    TestEqual(TEXT("Free Flight retains its issuer"), CareerQueue[1].Issuer, FlightOps);
    TestTrue(TEXT("Career mission can start"), Career.Start(Pilot, OtherOrders[0]));
    TestFalse(TEXT("Replay cannot interrupt an active career mission"),
        Career.QueueTestReplay(Pilot, 103, Issuer, History, true));
    return true;
}
#endif
