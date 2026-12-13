#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Sound/SoundWave.h"
#include "Misc/PackageName.h"
#include "MusicManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAreaScoreTest,"Starshatter.Audio.AreaScore",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAreaScoreTest::RunTest(const FString&)
{
    for (const TCHAR* Cue : {
        TEXT("SSW_Briefing_ColdChart"),
        TEXT("SSW_Briefing_GreyMeridian"),
        TEXT("SSW_Briefing_OrdersAtDawn"),
        TEXT("SSW_Credits_BeyondThralis"),
        TEXT("SSW_Debriefing_HomeVector"),
        TEXT("SSW_Debriefing_NamesOnGlass"),
        TEXT("SSW_Defeat_EmptyBerth"),
        TEXT("SSW_Defeat_LastTransmission"),
        TEXT("SSW_Intro_FirstWatch"),
        TEXT("SSW_Launch_ClearTheRails"),
        TEXT("SSW_Launch_GoForBurn"),
        TEXT("SSW_Launch_Outbound"),
        TEXT("SSW_Promotion_DressBlues"),
        TEXT("SSW_Promotion_SilverWings"),
        TEXT("SSW_Recovery_ApproachLights"),
        TEXT("SSW_Recovery_GreenDeck"),
        TEXT("SSW_Victory_HoldTheLine"),
        TEXT("SSW_Victory_SunriseOverJarnell")
    })
    {
        TArray<FString> Fields;
        FString(Cue).ParseIntoArray(Fields, TEXT("_"));
        if (!TestEqual(TEXT("Area cue name"), Fields.Num(), 3)) continue;
        const FString Path = FString::Printf(TEXT("/Game/Audio/Music/%s/%s.%s"), *Fields[1], Cue, Cue);
        TestFalse(TEXT("No duplicate in music root"), FPackageName::DoesPackageExist(FString(TEXT("/Game/Audio/Music/")) + Cue));
        auto* Wave = LoadObject<USoundWave>(nullptr, *Path);
        if (TestNotNull(Cue, Wave))
        {
            TestTrue(Cue, Wave->Duration > 30.f && !Wave->IsLooping());
        }
    }
    if (auto* Music = MusicManager::GetInstance())
    {
        for (MusicMode Mode : {MusicMode::INTRO, MusicMode::BRIEFING, MusicMode::DEBRIEFING,
            MusicMode::PROMOTION, MusicMode::LAUNCH, MusicMode::RECOVERY, MusicMode::VICTORY,
            MusicMode::DEFEAT, MusicMode::CREDITS})
            TestTrue(TEXT("Area has its own playlist"), Music->CheckMode(Mode) == Mode);
    }
    return true;
}
#endif

