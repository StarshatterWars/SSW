#include "StationPA.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Sound/SoundWave.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStationPATest,"Starshatter.Audio.StationPA",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FStationPATest::RunTest(const FString&)
{
    TestTrue(TEXT("Regional transfer is silent"),FStationPA::Transit(TEXT("Renser"),TEXT("Renser"),false,false).IsEmpty());
    TestTrue(TEXT("Unknown origin is silent"),FStationPA::Transit(TEXT(""),TEXT("Marak"),false,false).IsEmpty());
    auto Calls=FStationPA::Transit(TEXT("Jarnell"),TEXT("Marak"),false,false);
    TestTrue(TEXT("Jump uses both system names in order"),Calls==TArray<FString>{
        TEXT("Departing_Jarnell"),TEXT("Jumping_Marak"),TEXT("Arriving_Marak")});
    Calls.Append(FStationPA::Transit(TEXT("Marak"),TEXT("Marak"),false,true));
    Calls.Append(FStationPA::Transit(TEXT("Marak"),TEXT("Marak"),true,false));
    TestTrue(TEXT("Surface transitions"),Calls.Num()==5 && Calls[3]==TEXT("BreakingOrbit") && Calls[4]==TEXT("EnteringOrbit"));
    for (FString Bank : {TEXT("Orion"),TEXT("Manticore"),TEXT("GroundBase")})
    {
        TArray<FString> List;
        if (Bank!=TEXT("GroundBase")) List=Calls;
        for (int I=1;I<=9;++I) List.Add(FString::Printf(TEXT("Routine_%02d"),I));
        List.Add(Bank+TEXT("Bed"));
        for (const FString& Cue : List)
        {
            const FString Path=FString::Printf(TEXT("/Game/Audio/Announcements/%s/%s.%s"),*Bank,*Cue,*Cue);
            auto* Wave=LoadObject<USoundWave>(nullptr,*Path);
            if (!TestNotNull(*Path,Wave)) continue;
            const bool bBed=Cue.EndsWith(TEXT("Bed"));
            TestTrue(*Cue,Wave->IsLooping()==bBed && (bBed ? FMath::IsNearlyEqual(Wave->Duration,600.f,.1f)
                : Wave->GetDuration()>.4f && Wave->GetDuration()<15.f));
        }
    }
    return true;
}
#endif
