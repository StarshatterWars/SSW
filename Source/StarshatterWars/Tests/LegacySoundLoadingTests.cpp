#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "DataLoader.h"
#include "AudioRouting.h"
#include "Sound.h"
#include "Sound/SoundWave.h"
#include "UObject/GarbageCollection.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacySoundLoadingTest,"Starshatter.Audit.F07.LegacySoundLoading",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FLegacySoundLoadingTest::RunTest(const FString& Parameters)
{
    USoundBase* Native = SSWAudioRouting::LoadAsset(TEXT("/Game/Audio/Sounds/Tires.Tires"));
    TestNotNull(TEXT("Unreal can load the cooked sound object path"), Native);
    TestEqual(TEXT("Historical sound name resolves the same imported asset"),
        SSWAudioRouting::LoadAsset(TEXT("Tires.wav")), Native);
    TestNotNull(TEXT("Training callout resolves in the imported voice bank"),
        SSWAudioRouting::LoadAsset(TEXT("Train-01-01")));
    TestNotNull(TEXT("Previous rank sound ID resolves in the imported rank bank"),
        SSWAudioRouting::LoadAsset(TEXT("Awards/Rank0.wav")));
    TestNull(TEXT("Unknown optional references have no playback asset"),
        SSWAudioRouting::LoadAsset(TEXT("Audit_Missing_12345.wav"), true));
    const auto* Alert = Cast<USoundWave>(SSWAudioRouting::LoadAsset(TEXT("AlarmLoop")));
    TestTrue(TEXT("The HUD alarm uses a looping Unreal wave"), Alert && Alert->bLooping && Alert->Duration > 0.f);
    const auto* MissileLock = Cast<USoundWave>(SSWAudioRouting::LoadAsset(TEXT("MissileLockLoop")));
    TestTrue(TEXT("Missile lock has a native looping variant"), MissileLock && MissileLock->bLooping && MissileLock->Duration > 0.f);
    TestTrue(TEXT("HUD volume preserves centibel conversion"),
        FMath::IsNearlyEqual(SSWAudioRouting::VolumeMultiplier(-2000), 0.1f));
    for (const TCHAR* Name : {TEXT("mfd_mode"), TEXT("nav_mode"), TEXT("wep_mode"), TEXT("wep_disp"),
        TEXT("hud_mode"), TEXT("hud_widget"), TEXT("shield_level"), TEXT("tac_accept"), TEXT("tac_reject")})
        TestNotNull(FString::Printf(TEXT("HUD cue %s loads as an Unreal asset"), Name), SSWAudioRouting::LoadAsset(Name));
    for (const TCHAR* Name : {TEXT("Train-03-03"), TEXT("Train-04-01"), TEXT("Train-05-01"), TEXT("Train-06-01"), TEXT("Train-07-18")})
        TestNotNull(FString::Printf(TEXT("Recovered training cue %s loads through the shared resolver"), Name), SSWAudioRouting::LoadAsset(Name));
    DataLoader Loader;Loader.SetDataPath("Sounds/");USound* Sound=nullptr;
    TestTrue(TEXT("Legacy WAV name resolves actual imported UE sound"),Loader.LoadSound("Tires.wav",Sound,USound::LOCALIZED|USound::LOC_3D)!=0);
    if(!TestNotNull(TEXT("Sound wrapper created"),Sound))return false;
    ON_SCOPE_EXIT {if(IsValid(Sound))Sound->Release();};
    TestTrue(TEXT("Loaded sound is ready and owns a GC root"),Sound->IsReady()&&Sound->IsRooted()&&Sound->SoundAsset!=nullptr);
    TestEqual(TEXT("Spatial flags preserved"),Sound->GetFlags(),DWORD(USound::LOCALIZED|USound::LOC_3D));
    TestEqual(TEXT("Resolver uses Audio/Sounds content"),Sound->AssetReference,FString(TEXT("/Game/Audio/Sounds/Tires.Tires")));
    USound* Copy=Sound->Duplicate();TestTrue(TEXT("Duplicate owns independent legacy lifetime"),Copy && Copy!=Sound && Copy->IsRooted());
    if(Copy)
    {
        TestTrue(TEXT("Duplicate shares asset, not playback component"),Copy->SoundAsset==Sound->SoundAsset && Copy->AudioComp==nullptr);
        TWeakObjectPtr<USound> Weak=Copy;CollectGarbage(RF_NoFlags);
        TestTrue(TEXT("Raw legacy pointer survives collection until released"),Weak.IsValid());
        Copy->bReleaseWhenFinished=true;Copy->HandleFinished();
        TestFalse(TEXT("One-shot completion releases GC root"),Copy->IsRooted());
        TestTrue(TEXT("One-shot completion clears asset and state"),Copy->IsDone()&&Copy->SoundAsset==nullptr);
    }
    Sound->HandleFinished();TestTrue(TEXT("Reusable prototype remains rooted after completion"),Sound->IsRooted());
    USound* Explicit=nullptr;
    TestTrue(TEXT("Explicit object paths supported"),Loader.LoadSound("/Game/Audio/Sounds/Tires.Tires",Explicit,0,true)!=0);
    if(Explicit)Explicit->Release();
    USound* Gear=nullptr;TestTrue(TEXT("Second actual sound resolves independently"),Loader.LoadSound("GearTransit.wav",Gear,0,true)!=0);
    if(Gear)Gear->Release();
    for(int32 Clip=1;Clip<=10;++Clip)
    {
        const FString Name=FString::Printf(TEXT("Train-01-%02d"),Clip);
        USound* Voice=nullptr;
        TestTrue(Name+TEXT(" resolves from bare training voice name"),Loader.LoadSound(TCHAR_TO_UTF8(*Name),Voice,USound::AMBIENT,true)!=0);
        if(Voice) {TestTrue(Name+TEXT(" has an Unreal sound asset"),Voice->IsReady()&&Voice->SoundAsset!=nullptr);Voice->Release();}
    }
    USound* Missing=Sound;TestEqual(TEXT("Missing optional sound returns failure"),Loader.LoadSound("Audit_Missing_12345.wav",Missing,0,true),0);
    TestNull(TEXT("Failure clears output pointer"),Missing);
    Loader.EnableMedia(false);TestEqual(TEXT("Legacy media disable honored"),Loader.LoadSound("Tires.wav",Missing,0,true),0);
    const FString LongRef=TEXT("/Game/Audio/SomeVeryLongFolderName/AnotherLongFolderName/AnotherFolder/Tires.Tires");
    Sound->SetFilename(TCHAR_TO_UTF8(*LongRef));TestEqual(TEXT("Asset reference is not truncated to legacy display buffer"),Sound->AssetReference,LongRef);
    Sound->Release();TestFalse(TEXT("Explicit Release relinquishes root"),Sound->IsRooted());
    return true;
}
#endif
