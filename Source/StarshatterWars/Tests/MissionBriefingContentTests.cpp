#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "MissionBriefingContent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMissionBriefingContentTest, "Starshatter.Mission.SharedBriefingContent",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMissionBriefingContentTest::RunTest(const FString&)
{
    Mission Model;
    Model.SetSystem("Janus");
    Model.SetRegion("Janek");
    Model.SetDescription("Carrier launch and recovery.");
    Model.SetObjective("Return to Archon.");
    Model.SetSituation("Third Fleet training exercise.");
    const FString Body = MissionBriefingContent::Build(Model);
    TestTrue(TEXT("Briefing contains its origin"), Body.Contains(TEXT("Janus / Janek")));
    TestTrue(TEXT("Description remains available in live objectives"), Body.Contains(TEXT("Carrier launch and recovery.")));
    TestTrue(TEXT("Objectives retained"), Body.Contains(TEXT("Return to Archon.")));
    TestTrue(TEXT("Situation retained"), Body.Contains(TEXT("Third Fleet training exercise.")));
    Model.SetDescription("");
    TestFalse(TEXT("Missing description does not create a blank section"), MissionBriefingContent::Build(Model).Contains(TEXT("BRIEFING\n")));
    const MissionText::FTokens Tokens{TEXT("Captain"), TEXT("Alex $GROUP"), TEXT("Third Fleet"), TEXT("Day 03 08:15:00")};
    TestEqual(TEXT("Intel tokens resolve once and repeated tokens keep the same value"),
        MissionText::Expand(TEXT("TO: $RANK $NAME\nCO: $GROUP\nPATH: $GROUP\nTimestamp: $TIME"), Tokens),
        FString(TEXT("TO: Captain Alex $GROUP\nCO: Third Fleet\nPATH: Third Fleet\nTimestamp: Day 03 08:15:00")));
    TestEqual(TEXT("Unknown tokens and currency remain intact"),
        MissionText::Expand(TEXT("$RANKING, $NAME. 500 $"), Tokens), FString(TEXT("$RANKING, Alex $GROUP. 500 $")));
    Model.SetDescription("Report to $GROUP at $TIME.");
    TestFalse(TEXT("The shared briefing body expands authored placeholders"), MissionBriefingContent::Build(Model).Contains(TEXT("$")));
    return true;
}
#endif
