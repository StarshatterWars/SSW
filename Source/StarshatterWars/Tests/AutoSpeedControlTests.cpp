#include "AutomaticDrive.h"
#include "AutoSpeedControl.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "NativeFlightPhysics.h"
#include "ReturnCruise.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoSpeedControlTest, "Starshatter.Flight.AutoSpeedControl",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAutoSpeedControlTest::RunTest(const FString&)
{
    for (double Response : {.10,.30})
    {
        for (int Hz : {15,60,120})
        {
            FAutomaticDrive Drive;
            Drive.ResponseSeconds=Response;
            float Forward=1000.f, Brake=0.f;
            for (int Frame=0; Frame<Hz; ++Frame)
            {
                FScopedDriveForces Filter(Drive,1./Hz,Forward,Brake);
                const double T=double(Frame+1)/(Hz*Response);
                const double Expected=1000.*(1.-(1.+T)*FMath::Exp(-T));
                if (!FMath::IsNearlyEqual(double(Forward),Expected,.001)) return false;
            }
            TestEqual(TEXT("Command preserved"),Forward,1000.f);
            Forward=0.f;
            Brake=-1000.f;
            Drive.Advance(1./Hz,Forward,Brake);
            TestTrue(TEXT("No instant reversal"),Forward>0.f && Brake<0.f && Brake>-200.f);
            Drive={};
            Forward=400.f;
            Drive.Advance(1./Hz,Forward,Brake);
            TestEqual(TEXT("Manual bypass"),Forward,400.f);
        }
    }
    TestEqual(TEXT("Falcon turn leaves steady loads powered"),SSWReturnCruise::JetBudget(65.,40.,100.),25.);
    TestEqual(TEXT("No spare power during outage"),SSWReturnCruise::JetBudget(12.,20.,100.),0.);
    TestEqual(TEXT("Jet use never exceeds demand"),SSWReturnCruise::JetBudget(100.,5.,15.),15.);
    TestEqual(TEXT("Small course corrections remain unchanged"),FAutoSpeedControl::ReturnTurnScale(.08,.03),1.);
    TestTrue(TEXT("Large return turns keep steering direction and limit magnitude"),
        FMath::IsNearlyEqual(FAutoSpeedControl::ReturnTurnScale(.8,.6),.18,.0001));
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
    for (double Dt : {1./24., 1./30., 1./60., 1./120.})
    {
        FNativeFlightState State;
        State.arcade_velocity = (State.cam.vpn() + .1 * State.cam.vrt()).GetSafeNormal() * 252.;
        auto Manual = State;
        Manual.ArcadeStep(Dt);
        TestTrue(TEXT("Manual arcade turns still bleed speed"),Manual.arcade_velocity.Size()<250.);
        State.bReturnCruiseTurn = true;
        State.ArcadeStep(Dt);
        TestTrue(TEXT("Return turn preserves cruise speed"),State.arcade_velocity.Equals(State.cam.vpn()*252.,.001));
        State.drag = .2f;
        State.ArcadeStep(Dt);
        TestTrue(TEXT("Return still responds to drag"),State.arcade_velocity.Size()<252.);
        // Replay the waypoint 5 slowdown with one second of drag response.
        double ApproachPower = 95.59, ApproachSpeed = 382.22;
        for (int32 I=0; I<int32(16./Dt); ++I)
        {
            const double Settled = 252.*FMath::Pow(ApproachPower / 70.02, 4.) *
                FMath::Min(1., FMath::Pow(290. / ApproachSpeed, 3.));
            const auto Next = FAutoSpeedControl::ReturnCruise(250., ApproachSpeed, ApproachPower, Dt, Settled);
            if (Next.Throttle > ApproachPower + .001 || Next.Brake > 0.) return false;
            ApproachPower = Next.Throttle;
            ApproachSpeed += (Settled - ApproachSpeed) * (1. - FMath::Exp(-Dt));
            if (ApproachSpeed < 249.) return false;
        }
        TestTrue(TEXT("Waypoint 5 settles without a rebound"),FMath::Abs(ApproachSpeed-250.)<2.);
        double Power = 95.59;
        for (int32 I=0; I<int32(20./Dt); ++I)
        {
            // Include a one-second speed loss as the fighter turns toward the carrier.
            const double Measured = .045 * Power * Power - (I*Dt >= 12. && I*Dt < 13. ? 100. : 0.);
            const auto CruiseCmd = FAutoSpeedControl::ReturnCruise(250., Measured, Power, Dt);
            if (FMath::Abs(CruiseCmd.Throttle-Power)>6.*Dt+.001 || CruiseCmd.Brake>0. || CruiseCmd.Throttle<70.)
                return false;
            Power = CruiseCmd.Throttle;
        }
        TestTrue(TEXT("RTB power settles after a transient turn"), FMath::Abs(.045*Power*Power-250.)<4.);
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
