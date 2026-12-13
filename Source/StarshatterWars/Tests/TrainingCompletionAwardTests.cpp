#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "TrainingCompletion.h"
#include "PlayerCharacter.h"
#include "AwardInfoRegistry.h"
#include "StarshatterGameDataSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/DataTable.h"
#include "SimEvent.h"
#include "Misc/ScopeExit.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrainingCompletionAwardTest,"Starshatter.Training.CompletionAward",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FTrainingCompletionAwardTest::RunTest(const FString&)
{
    const auto OldRanks=UAwardInfoRegistry::RankTable, OldMedals=UAwardInfoRegistry::MedalTable;
    UObject* OldContext=PlayerCharacter::GWorldContextForSave;
    ON_SCOPE_EXIT { UAwardInfoRegistry::Initialize(OldRanks.Get(),OldMedals.Get());PlayerCharacter::GWorldContextForSave=OldContext; };
    PlayerCharacter::GWorldContextForSave=nullptr;
    auto* Data=NewObject<UStarshatterGameDataSubsystem>(NewObject<UGameInstance>());Data->LoadAwardsJson();
    FS_PlayerGameInfo State;State.Campaign=1;State.Rank=1;
    for(int32 Lesson=101;Lesson<=103;++Lesson)State.MarkMissionCompleted(1,Lesson);
    TestFalse(TEXT("Promotion alone does not complete training"),TrainingCompletion::Record(State));
    TestFalse(TEXT("No completion flag before T4"),State.IsCampaignComplete(1));
    PlayerCharacter Pilot;Pilot.FromPlayerInfo(State);
    TestFalse(TEXT("T1 through T3 do not grant the ribbon"), Pilot.GrantBasicFlightTrainingRibbon(State));
    State.MarkMissionCompleted(1,104);
    TestTrue(TEXT("T1 through T4 grant the ribbon immediately"), Pilot.GrantBasicFlightTrainingRibbon(State));
    TestTrue(TEXT("All four lessons complete the campaign"), State.IsCampaignComplete(1));
    TestEqual(TEXT("Ribbon is written into profile progress"), State.MedalsMask & 8, 8);
    TestFalse(TEXT("Repeated completion does not grant it again"), Pilot.GrantBasicFlightTrainingRibbon(State));
    ShipStats Stats("Training award fixture");
    TestFalse(TEXT("The later stats pass cannot duplicate the ribbon"), Pilot.EarnedAward(8,false,&Stats));
    FS_PlayerGameInfo Saved;Pilot.ToPlayerInfo(Saved);PlayerCharacter Reloaded;Reloaded.FromPlayerInfo(Saved);
    TestTrue(TEXT("Completion survives profile round trip"),Reloaded.HasCompletedCampaign(1));
    TestEqual(TEXT("Medal remains enumerated for logbook display"),Reloaded.Medal(0),8);
    if(const auto* Medal=UAwardInfoRegistry::FindMedal(8))
        TestEqual(TEXT("Correct training award display name"),Medal->Name,FString(TEXT("Basic Flight Training")));
    else AddError(TEXT("Training medal missing from JSON"));
    return true;
}
#endif
