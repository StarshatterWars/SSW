#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "OrionCommandRoster.h"
#include "Widgets/SWidget.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionCommandRosterTest, "Starshatter.CampaignUI.OrionCommandRoster",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionCommandRosterTest::RunTest(const FString&)
{
    const TSharedRef<SWidget> Roster = MakeOrionCommandRoster();
    return TestEqual(TEXT("The packaged roster loads into the scrollable Command view"),
        Roster->GetType(), FName(TEXT("SScrollBox")));
}
#endif
