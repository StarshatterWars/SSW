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
    FS_PlayerGameInfo Legacy;
    Legacy.Rank=1; Legacy.bTrainingGraduate=true; Legacy.MarkMissionCompleted(1,103);
    TestTrue(TEXT("Legacy T3 flag is migrated"),TrainingCompletion::Normalize(Legacy));
    TestTrue(TEXT("Commission retained without missing credits"),Legacy.bStartedAsEnsign && !Legacy.bTrainingGraduate && !Legacy.HasCompletedMission(1,900003));
    TestFalse(TEXT("Migration is idempotent"),TrainingCompletion::Normalize(Legacy));
    FS_PlayerGameInfo State;State.Campaign=1;State.Rank=1;
    for(int32 Lesson=101;Lesson<=103;++Lesson)State.MarkMissionCompleted(1,Lesson);
    TestFalse(TEXT("Promotion alone does not complete training"),TrainingCompletion::Record(State));
    TestFalse(TEXT("No completion flag before T4"),State.IsCampaignComplete(1));
    PlayerCharacter Pilot;Pilot.FromPlayerInfo(State);
    TestFalse(TEXT("T1 through T3 do not grant the ribbon"), Pilot.GrantBasicFlightTrainingRibbon(State));
    State.MarkMissionCompleted(1,104);
    TestFalse(TEXT("An old four-lesson record lacks the circuit"),TrainingCompletion::Record(State));
    Pilot.AddPoints(500);
    TestEqual(TEXT("Combat points cannot skip the circuit"),Pilot.GetRank(),0);
    State.MarkMissionCompleted(1,MentorCircuit::MissionId);
    Pilot.CompleteFlightTraining();
    TestEqual(TEXT("All five lessons earn Ensign"),Pilot.GetRank(),1);
    TestTrue(TEXT("T1 through T5 grant the ribbon immediately"), Pilot.GrantBasicFlightTrainingRibbon(State));
    TestTrue(TEXT("All five lessons complete the campaign"), State.IsCampaignComplete(1));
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
