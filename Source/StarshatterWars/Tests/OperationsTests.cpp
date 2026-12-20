#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "SimContact.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsTracking,"Starshatter.Operations.Tracking",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsTracking::RunTest(const FString&)
{
    TestTrue(TEXT("Before expiry"), SimContact::Freshness(9999,0,10.) > 0.);
    TestEqual(TEXT("At expiry"), SimContact::Freshness(10000,0,10.),0.);
    TestEqual(TEXT("After expiry"), SimContact::Freshness(10001,0,10.),0.);
    TestEqual(TEXT("Clock rollover"), SimContact::Freshness(250,0xffffff06u,1.),.5);
    SimContact Source, Shared;
    Source.sampled = Source.pending = true;
    Source.time = 100;
    Source.loc = FVector(10,20,30);
    TestTrue(TEXT("New report"),Source.ConsumeObservation());
    Shared.Merge(&Source);
    TestFalse(TEXT("No republishing"),Source.ConsumeObservation());
    Source.time = 90;
    Source.loc = FVector::ZeroVector;
    Shared.Merge(&Source);
    TestEqual(TEXT("No backwards time"),uint32(Shared.time),100u);
    TestTrue(TEXT("Preserve observed position"),Shared.Location().Equals(FVector(10,20,30)));
    return true;
}
#endif
