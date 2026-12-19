#include "AutoSpeedControl.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoSpeedControlTest, "Starshatter.Flight.AutoSpeedControl",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAutoSpeedControlTest::RunTest(const FString&)
{
    const auto First = FAutoSpeedControl::Step(250, 0, 0, 0.5, 0, 1);
    const auto Second = FAutoSpeedControl::Step(250, 0, First.Throttle, 0.5, 0, 1);
    const auto Whole = FAutoSpeedControl::Step(250, 0, 0, 1.0, 0, 1);
    TestEqual(TEXT("Stable error gives the same ramp across frame sizes"), Second.Throttle, Whole.Throttle);
    TestTrue(TEXT("Large waypoint error commands strong acceleration"), Whole.Throttle >= 80);
    const auto Cruise = FAutoSpeedControl::Step(250, 250, 100, 1.0, 0, 1);
    TestEqual(TEXT("At space cruise speed throttle settles at zero"), Cruise.Throttle, 0.0);
    TestEqual(TEXT("At target speed coast without braking"), Cruise.Brake, 0.0);
    const auto Approach = FAutoSpeedControl::Step(75, 130, 100, 0.2, 0, 0.25);
    TestEqual(TEXT("Brake waits for throttle to ramp down"), Approach.Brake, 0.0);
    const auto Arrest = FAutoSpeedControl::Step(75, 130, Approach.Throttle, 1.0, 0, 0.25);
    TestEqual(TEXT("Carrier approach caps braking"), Arrest.Brake, 0.25);
    const auto Runway = FAutoSpeedControl::Step(300, 300, 20, 0.016, 20, 0.25);
    TestEqual(TEXT("Runway approach retains airborne minimum throttle"), Runway.Throttle, 20.0);
    for (double Dt : {1./30., 1./60., 1./120.})
    {
        double Applied = 0., Speed = 0.;
        for (int32 I=0; I<int32(20./Dt); ++I)
        {
            const auto Cmd = FAutoSpeedControl::ReturnStep(250., Speed, Applied, Dt, .25);
            if (FMath::Abs(Cmd.Throttle-Applied)>25.*Dt+.001 || (Applied>.01 && Cmd.Brake>0.))
                return false;
            Applied = Cmd.Throttle;
            Speed += (200.*FMath::Square(Applied*.01)-.2*Speed)*Dt;
        }
        TestTrue(TEXT("Return accelerates from rest and settles in cruise"), Speed>215. && Speed<250.);
    }
    return true;
}
#endif
