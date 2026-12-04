#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "MissionNavDlg.h"
#include "MissionBriefingDlg.h"
#include "Mission.h"
#include "Orbital.h"
#include "SSWGameInstance.h"
#include "StarSystem.h"
#include "StarshatterEnvironmentSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBriefingMissionSystemTest,
    "Starshatter.Briefing.MissionSystemSelection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBriefingMissionSystemTest::RunTest(const FString& Parameters)
{
    Mission FirstMission;
    FirstMission.SetSystem("  Solus  ");
    Mission SecondMission;
    SecondMission.SetSystem("Solus");
    UMissionBriefingDlg* Briefing = NewObject<UMissionBriefingDlg>();
    UMissionNavDlg* Navigation = NewObject<UMissionNavDlg>();
    Navigation->SetParentDlg(Briefing);
    Navigation->HandleGalaxySystemSelected(TEXT("Previous system"));
    Briefing->SetMission(&FirstMission);
    Navigation->RefreshFromMission();
    TestEqual(TEXT("Authored system is selected even before runtime system resolution"),
        Navigation->GetSelectedGalaxySystemName(), FString(TEXT("Solus")));

    Navigation->HandleGalaxySystemSelected(TEXT("Inspected system"));
    Navigation->RefreshFromMission();
    TestEqual(TEXT("Same-mission refresh preserves manual browsing"),
        Navigation->GetSelectedGalaxySystemName(), FString(TEXT("Inspected system")));

    Briefing->SetMission(&SecondMission);
    Navigation->RefreshFromMission();
    TestEqual(TEXT("New mission resets a prior browsing selection"),
        Navigation->GetSelectedGalaxySystemName(), FString(TEXT("Solus")));

    SecondMission.SetSystem("Changed system");
    Navigation->RefreshFromMission();
    TestEqual(TEXT("Changed mission system resets the default"),
        Navigation->GetSelectedGalaxySystemName(), FString(TEXT("Changed system")));
    Briefing->SetMission(nullptr);
    Navigation->RefreshFromMission();
    TestTrue(TEXT("Missing mission clears stale selection"), Navigation->GetSelectedGalaxySystemName().IsEmpty());
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJanusOrbitalChartTest,
    "Starshatter.Navigation.JanusOrbitalChart",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJanusOrbitalChartTest::RunTest(const FString&)
{
    auto* Instance = NewObject<USSWGameInstance>();
    auto* Environment = NewObject<UStarshatterEnvironmentSubsystem>(Instance);
    Environment->GetSSWInstance();
    Environment->LoadGalaxyMap();
    const auto* Janus = Environment->GalaxyDataArray.FindByPredicate(
        [](const FS_Galaxy& System) { return System.Name == TEXT("Janus"); });
    if (!TestNotNull(TEXT("Janus is in the authored galaxy"), Janus)) return false;

    StarSystem System("Janus", FVector::ZeroVector, Janus->Iff, Star::G);
    System.HydrateFromEnvironment(*Janus, nullptr);
    Orbital* Lanos = System.FindOrbital("Lanos");
    if (!TestNotNull(TEXT("Lanos moon is in the runtime system"), Lanos) ||
        !TestTrue(TEXT("Lanos resolves to a moon"), Lanos->GetType() == Orbital::MOON))
        return false;

    auto* Navigation = NewObject<UMissionNavDlg>();
    Navigation->SetInMissionNavigation(true);
    Navigation->BrowseDestination({ENavigationDestinationKind::System, TEXT("Janus"), TEXT("Janus"), {}});
    Navigation->BrowseDestination({ENavigationDestinationKind::Body, TEXT("Janus"), TEXT("Lanos"), {}});
    TestEqual(TEXT("Moon is selected"), Navigation->GetChartSelection().Name, FString(TEXT("Lanos")));
    if (!TestTrue(TEXT("Moon can open its orbital chart"), Navigation->EnterOrbitalChart(*static_cast<OrbitalBody*>(Lanos))))
        return false;
    TestEqual(TEXT("Moon chart stays in Janus"), Navigation->GetChartSelection().System, FString(TEXT("Janus")));
    TestTrue(TEXT("Moon chart selects an authored sector"), !Navigation->GetChartSelection().Sector.IsEmpty());

    const FNavigationDestination Station{
        ENavigationDestinationKind::Station, TEXT("Janus"), TEXT("Janek Station"), TEXT("Janek")};
    TestTrue(TEXT("Station search is case insensitive"), Station.Matches(TEXT("janek station")));
    Navigation->BrowseDestination(Station);
    TestEqual(TEXT("Station is selected"), Navigation->GetChartSelection().Name, Station.Name);
    Navigation->ReturnToSystemChart();
    TestTrue(TEXT("Returning from orbital view clears sector selection"), Navigation->GetChartSelection().Sector.IsEmpty());
    return true;
}
#endif
