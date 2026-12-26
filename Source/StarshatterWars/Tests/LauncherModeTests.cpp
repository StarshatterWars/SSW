#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "RuntimeFeaturePolicy.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWLaunchModes, "Starshatter.Phase8.LauncherModes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSSWLaunchModes::RunTest(const FString&)
{
    const auto Parse = FSSWFeaturePolicy::ParseLaunchMode;
    TestTrue(TEXT("Default Play"), Parse(TEXT("")) == ESSWLaunchMode::Game);
    TestTrue(TEXT("Fighter arena"), Parse(TEXT("-SSWMode=StrikeWing")) == ESSWLaunchMode::StrikeWing);
    TestTrue(TEXT("Ground arena"), Parse(TEXT("-SSWMode=GROPOS")) == ESSWLaunchMode::Gropos);
    TestTrue(TEXT("Editor"), Parse(TEXT("-SSWMode=ModEditor")) == ESSWLaunchMode::ModEditor);
    TestTrue(TEXT("Unknown"), Parse(TEXT("-SSWMode=Other")) == ESSWLaunchMode::Game);
    TestTrue(TEXT("Dedicated flight takes precedence"), Parse(TEXT("-SSWMode=GROPOS -SSWFractalVerseClient")) == ESSWLaunchMode::Game);
    return true;
}
#endif
