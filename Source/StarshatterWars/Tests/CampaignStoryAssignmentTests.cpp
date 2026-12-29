#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "CampaignStoryRules.h"
#include "Misc/ScopeExit.h"
#include "ShipDesignRegistry.h"
#include "WeaponDesignRegistry.h"
#include "StarshatterShipDesignSubsystem.h"
#include "Engine/DataTable.h"
#include "Campaign.h"
#include "MissionInfo.h"
#include "Mission.h"
#include "MissionElement.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
    FS_CampaignMission MakeStory()
    {
        FS_CampaignMission Row;
        Row.Id=2201; Row.StoryCampaignId=2; Row.StoryUnlockScene=TEXT("07-Research-Lab");
        Row.StartTime=TEXT("01/00:00:00"); Row.MissionName=TEXT("Research Lab: Relief Corridor"); Row.Objective=TEXT("Protect the observatory");
        Row.DisplayType=EMissionDisplayType::PlayerMission; Row.Source=EMissionSource::Scripted; Row.MissionType=EMissionType::SWEEP;
        FS_MissionElement PilotFixture; PilotFixture.Design=TEXT("Falcon"); PilotFixture.Player=1; PilotFixture.Count=1;
        PilotFixture.Instruction.Add(FS_MissionInstruction()); Row.Element.Add(PilotFixture);
        return Row;
    }
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStoryAssignmentSeparationTest,"Starshatter.Campaign.StoryAssignmentSeparation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FStoryAssignmentSeparationTest::RunTest(const FString&)
{
    auto Row=MakeStory();
    TestTrue(TEXT("Explicit playable companion accepted"),CampaignStoryRules::IsPlayable(Row,2));
    TestFalse(TEXT("Unseen scene does not unlock assignment"),CampaignStoryRules::IsUnlocked(Row,2,false));
    TestTrue(TEXT("Presented scene unlocks its companion"),CampaignStoryRules::IsUnlocked(Row,2,true));
    TestFalse(TEXT("Foreign campaign cannot claim companion"),CampaignStoryRules::IsUnlocked(Row,3,true));
    Row.Scene=TEXT("07-Research-Lab");
    TestFalse(TEXT("Original cinematic remains cinematic"),CampaignStoryRules::IsPlayable(Row,2));
    TestEqual(TEXT("Scene key is preserved"),Row.Scene,FString(TEXT("07-Research-Lab")));
    Row.Scene.Empty(); Row.Element[0].Design=TEXT("CameraPod");
    TestFalse(TEXT("Camera-player flag does not turn scene into playable combat"),CampaignStoryRules::IsPlayable(Row,2));
    Row=MakeStory(); Row.Element[0].Instruction.Empty();
    TestFalse(TEXT("No objective instructions means no invented combat"),CampaignStoryRules::IsPlayable(Row,2));
    Row=MakeStory(); Row.StoryUnlockScene.Empty();
    TestFalse(TEXT("Unbound companion cannot bypass trigger"),CampaignStoryRules::IsPlayable(Row,2));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStoryAssignmentRegistryTest,"Starshatter.Campaign.StoryAssignmentRegistry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FStoryAssignmentRegistryTest::RunTest(const FString&)
{
    FS_Campaign Data; Data.Index=1; Data.Name=TEXT("Story fixture"); Data.Start=TEXT("01/00:00:00");
    Data.StoryMissions.Add(MakeStory()); Data.StoryMissions.Add(MakeStory());
    auto Scene=MakeStory(); Scene.Id=207; Scene.Scene=TEXT("07-Research-Lab");
    Data.Missions.Add(Scene);
    FS_CampaignMissionList SceneList; SceneList.Start=TEXT("01/00:00:00"); SceneList.Id=207; SceneList.Name=TEXT("Research Lab cinematic");
    Data.MissionList.Add(SceneList);
    struct FStoryCampaignFixture : Campaign { using Campaign::Campaign; using Campaign::SetCampaignData; };
    FStoryCampaignFixture Runtime(2,"Story fixture",true); Runtime.SetCampaignData(&Data); Runtime.LoadFromData(Data);
    TestTrue(TEXT("Original scene remains excluded from player offerings"),Runtime.IsCutsceneMission(207));
    TestEqual(TEXT("Companion ID deduplicated"),Runtime.GetStoryMissionList().size(),1);
    TestTrue(TEXT("Companion data lookup keeps original ID"),Runtime.FindStoryMissionData(2201)!=nullptr);
    Runtime.GetMissionList().destroy();
    TestEqual(TEXT("Generated list rebuild cannot delete companion assignment"),Runtime.GetStoryMissionList().size(),1);
    TestEqual(TEXT("Companion ID unchanged"),Runtime.GetStoryMissionList()[0]->id,2201);
    Runtime.Clear();
    TestEqual(TEXT("Full campaign clear releases companion metadata"),Runtime.GetStoryMissionList().size(),0);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBrokenCircuitStory,"Starshatter.Campaign.StoryAssignmentBrokenCircuit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBrokenCircuitStory::RunTest(const FString&)
{
    FString Json;
    FS_CampaignMission Row;
    const auto Path=FPaths::ProjectContentDir()/TEXT("GameData/Campaigns/02/Story/BrokenCircuit.json");
    if(!TestTrue(TEXT("Service assignment loads"),FFileHelper::LoadFileToString(Json,*Path) &&
        FJsonObjectConverter::JsonObjectStringToUStruct(Json,&Row)))return false;
    TestFalse(TEXT("No premature offer"),CampaignStoryRules::IsUnlocked(Row,2,false));
    TestTrue(TEXT("Available after blockade"),CampaignStoryRules::IsUnlocked(Row,2,true) &&
        Row.StoryUnlockScene==TEXT("03-Blockade-Broken") && Row.RequiredEmpire==EEMPIRE_NAME::Terellian);
    const auto PriorWeapons=WeaponDesignRegistry::GetAll();
    ON_SCOPE_EXIT
    {
        WeaponDesignRegistry::Clear();
        for(const auto& Pair:PriorWeapons)WeaponDesignRegistry::RegisterDesign(Pair.Key,Pair.Value);
    };
    auto* Weapons=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_WeaponDesign.DT_WeaponDesign"));
    if(!TestNotNull(TEXT("Weapons for flight participants"),Weapons))return false;
    for(const auto& Pair:Weapons->GetRowMap())
        WeaponDesignRegistry::RegisterDesign(Pair.Key,*reinterpret_cast<const FWeaponDesign*>(Pair.Value));
    const auto Previous=ShipDesignRegistry::GetAll();
    ON_SCOPE_EXIT
    {
        ShipDesignRegistry::Clear();
        for(const auto& Entry:Previous) ShipDesignRegistry::RegisterDesign(Entry.Key,Entry.Value);
    };
    auto* Designs=NewObject<UDataTable>();
    Designs->RowStruct=FShipDesign::StaticStruct();
    if(!UStarshatterShipDesignSubsystem::ImportJsonCatalog(*Designs,FPaths::ProjectContentDir()/TEXT("GameData/Ships/ships.json")))return false;
    for(const auto& Element:Row.Element)
    {
        const FName Key(*Element.Design);
        const auto* Design=Designs->FindRow<FShipDesign>(Key,TEXT("Story ship"));
        if(!TestNotNull(TEXT("Campaign ship design"),Design))return false;
        ShipDesignRegistry::RegisterDesign(Key,*Design);
    }
    Mission Model(Row.Id);
    if(!TestTrue(TEXT("Mission provisions"),Model.LoadFromCampaignMissionData(Row)))return false;
    if(!TestNotNull(TEXT("Falcon pilot"),Model.GetPlayer()))return false;
    TestEqual(TEXT("Sim route id"),Model.GetIdentity(),2206);
    TestFalse(TEXT("Relay instructions available without recorded VO"),Row.BriefingVoiceOver.IsEmpty());
    TestEqual(TEXT("Story captions use the authored relay script"),Model.GetBriefingCaptionText(),Row.BriefingVoiceOver);
    TestEqual(TEXT("Solus campaign"),Model.GetBriefingCampaignId(),2);
    TestEqual(TEXT("Reset, verify, return"),int32(Model.GetPlayer()->GetObjectives().size()),3);
    TestTrue(TEXT("Named satellite"),Row.Element.ContainsByPredicate([](const FS_MissionElement& E)
       {return E.Name==TEXT("Meridian Link") && E.Design==TEXT("Relay1") && E.Count==1 && E.IFFCode==1;}));
    return true;
}
#endif
