#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "FlightEditAccess.h"
#include "DriveGlow.h"
#include "PilotChart.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlightEditTests, "Starshatter.Phase7.FlightEdit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlightEditTests::RunTest(const FString&)
{
    TestFalse(TEXT("Wingman cannot edit"), FlightEditAccess::Qualified(6, 0, false));
    TestFalse(TEXT("Rank too low"), FlightEditAccess::Qualified(5, 6, true));
    TestTrue(TEXT("Qualified lead"), FlightEditAccess::Qualified(6, 6, true));
    FPilotChart Chart(nullptr);
    Chart.Avoid.Add(TEXT("Janus"));
    TestTrue(TEXT("Exclusion case insensitive"), Chart.Blocks(TEXT("JANUS")));
    TestFalse(TEXT("Unrelated system"), Chart.Blocks(TEXT("Jarnell")));
    using namespace DriveGlow;
    const float First = Step(0.f, true, 1.f, .016f);
    TestTrue(TEXT("Start without flash"), First > 0 && First < 1.2f);
    TestEqual(TEXT("Powered parking idle"), Step(0.f, true, 0.f, 1.f), 1.2f);
    TestEqual(TEXT("Full throttle"), Step(First, true, 1.f, 1.f), 6.f);
    TestEqual(TEXT("Power down"), Step(6.f, false, 1.f, 1.f), 0.f);
    TestTrue(TEXT("Healthy idle"), Powered(SYSTEM_STATUS::NOMINAL, true));
    TestFalse(TEXT("Parked off"), Powered(SYSTEM_STATUS::NOMINAL, false));
    TestFalse(TEXT("Damaged drive"), Powered(SYSTEM_STATUS::DEGRADED, true));
    TestFalse(TEXT("Power off"), Powered(SYSTEM_STATUS::NOMINAL, false));
    return true;
}
#endif
