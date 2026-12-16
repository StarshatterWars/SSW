#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "FlightEditAccess.h"
#include "FighterIdleGlow.h"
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
    using namespace FighterIdleGlow;
    TestTrue(TEXT("Fighter nozzle"), Applies(int32(CLASSIFICATION::FIGHTER)));
    TestTrue(TEXT("Healthy idle"), Powered(EOPSMode::ACTIVE, SYSTEM_STATUS::NOMINAL, true));
    TestFalse(TEXT("Parked"), Powered(EOPSMode::DOCKED, SYSTEM_STATUS::NOMINAL, true));
    TestFalse(TEXT("Damaged drive"), Powered(EOPSMode::ACTIVE, SYSTEM_STATUS::DEGRADED, true));
    TestFalse(TEXT("Power off"), Powered(EOPSMode::ACTIVE, SYSTEM_STATUS::NOMINAL, false));
    return true;
}
#endif
