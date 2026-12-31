#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "PilotFlightReplay.h"
#include "FractalVerseFlightGate.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPilotReplayTest,"Starshatter.FractalVerse.Flight.NativeOwnerReplay",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPilotReplayTest::RunTest(const FString&)
{
    FFractalVerseFlightGate Gate;
    FFractalVerseFlightInput Controls;
    Controls.Sequence=10;
    const FName Pilot(TEXT("ReplayPilot"));
    TestTrue(TEXT("Control bound"),Gate.Bind(Pilot,42) && Gate.Submit(Pilot,Controls,1.));
    TestEqual(TEXT("Not acknowledged on receipt"),Gate.Applied(Pilot),int64(0));
    Gate.MarkApplied(Pilot,10);
    TestEqual(TEXT("Ack after application"),Gate.Applied(Pilot),int64(10));
    TestFalse(TEXT("Old control refused"),Gate.Submit(Pilot,Controls,2.));
    Gate.Revoke(Pilot);
    TestEqual(TEXT("Unbind clears ack"),Gate.Applied(Pilot),int64(0));

    FSSWPilotFrame Frame;
    Frame.ShipId=42; Frame.Stamp=1.; Frame.Region=TEXT("Janek");
    Frame.Up=FVector(0,1,0); Frame.Forward=FVector(0,0,1);
    Frame.Velocity=Frame.Forward*100.; Frame.Rates=FVector(1.);
    Frame.Power=200; Frame.Boost=100; Frame.Thrusters=FVector(10.);
    FSSWPilotReplay Replay;
    FVector P=FVector::ZeroVector;
    FQuat Q=FQuat::Identity;
    TestTrue(TEXT("Seed"),Replay.Present(Frame,1.,0.,P,Q));
    uint64 Packed=0;
    for(int Axis=0;Axis<6;++Axis) Packed|=uint64(Axis==1?1022:511)<<(10*Axis);
    Replay.History.Push({1,1.,Packed,255});
    Replay.Present(Frame,1.05,0.,P,Q);
    TestTrue(TEXT("Before server reply, local throttle and yaw"),P.X>5. && Q.GetForwardVector().Y>0.);
    Replay.History.Push({2,1.05,Packed,255});
    Frame.Stamp=1.1; Frame.Ack=1; Frame.Origin.X=5.;
    Replay.Present(Frame,1.10,0.,P,Q);
    TestEqual(TEXT("Unconfirmed move retained"),int32(Replay.History.Count),1);
    TestTrue(TEXT("One 50 ms replay"),FMath::IsNearlyEqual(Replay.Spool,.06,1.e-5));
    TestTrue(TEXT("No snapshot pop"),FMath::Abs(P.X-10.)<.2);
    TestFalse(TEXT("Outage holds after 400 ms"),Replay.Present(Frame,1.6,0.,P,Q));
    Frame.Region=TEXT("Trellis"); Frame.Origin.X=100000.; Frame.Stamp=2.;
    Replay.Present(Frame,2.,0.,P,Q);
    TestTrue(TEXT("Sector transition clears prediction"),!Replay.History.Count && P.Equals(Frame.Origin,.001));
    for(uint8 Model=0;Model<=2;++Model)
    {
        Frame.Model=Model;
        Frame.Air=Model==1;
        Frame.Velocity=Model==2?FVector::ZeroVector:Frame.Forward*100.;
        Frame.Cruise=Model==2?Frame.Forward*100.:FVector::ZeroVector;
        const double Start=FPlatformTime::Seconds();
        constexpr int Runs=1000;
        for(int I=0;I<Runs;++I)
        {
            FSSWPilotReplay Sample;
            Sample.Hull=42; Sample.Region=Frame.Region;
            for(int J=0;J<8;++J) Sample.History.Push({J+2,2.+.05*J,Packed,255});
            if(!Sample.Present(Frame,2.4,.12,P,Q) || !FMath::IsNearlyEqual(Sample.Spool,.48,1.e-6)) return false;
        }
        AddInfo(FString::Printf(TEXT("Native model %d, 400 ms replay averaged %.3f us"),int32(Model),
            (FPlatformTime::Seconds()-Start)*1.e6/Runs));
    }
    return true;
}
#endif
