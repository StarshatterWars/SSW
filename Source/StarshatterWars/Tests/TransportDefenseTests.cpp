#if WITH_DEV_AUTOMATION_TESTS
#include "TransportDefense.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTransportDefenseTest,"Starshatter.Agents.TransportDefense",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTransportDefenseTest::RunTest(const FString&)
{
    const FVector Original(12000.,0.,0.);
    const FVector Attacker(500.,2000.,0.);
    const auto Escape=TransportDefense::Course(Original,Attacker,.6);
    const auto Missile=TransportDefense::Course(Original,Attacker,1.);
    TestTrue(TEXT("Steers away from the attacking side"),Escape.Y<0. && Missile.Y<Escape.Y);
    TestTrue(TEXT("Retains forward progress"),Missile.X>Original.X*.85);
    TestTrue(TEXT("Preserves travel budget"),FMath::IsNearlyEqual(Original.Size(),Missile.Size(),.001));
    TestTrue(TEXT("Head-on threat has a lateral break"),TransportDefense::Course(Original,Original,1.).Z!=0.);
    TestTrue(TEXT("No threat restores route"),TransportDefense::Course(Original,Attacker,0.)==Original);
    TestTrue(TEXT("Terminal corridor stays clear"),TransportDefense::Course(Original*.25,Attacker,1.)==Original*.25);
    return true;
}
#endif
