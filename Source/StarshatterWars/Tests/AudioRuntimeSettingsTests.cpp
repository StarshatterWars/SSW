#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "StarshatterAudioSubsystem.h"
#include "StarshatterAudioSettings.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundClass.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "AudioDevice.h"
#include "AudioThread.h"
#include "Sound/AudioSettings.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioRuntimeSettingsTest,"Starshatter.Audit.F09.AudioRuntimeSettings",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FAudioRuntimeSettingsTest::RunTest(const FString& Parameters)
{
    auto* GI=NewObject<UGameInstance>();auto* Audio=NewObject<UStarshatterAudioSubsystem>(GI);
    auto* Settings=NewObject<UStarshatterAudioSettings>();
    Settings->SetMasterVolume(0.4f);Settings->SetMusicVolume(0.2f);Settings->SetEffectsVolume(0.6f);Settings->SetVoiceVolume(0.8f);
    Audio->ApplyRuntimeSettings(*Settings);
    TestEqual(TEXT("Master applies independently"),Audio->GetMasterGain(),0.4f);
    TestEqual(TEXT("Music channel gain"),Audio->GetChannelGain(EStarshatterAudioChannel::Music),0.2f);
    TestEqual(TEXT("Effects channel gain"),Audio->GetChannelGain(EStarshatterAudioChannel::Effects),0.6f);
    TestEqual(TEXT("Voice channel gain"),Audio->GetChannelGain(EStarshatterAudioChannel::Voice),0.8f);
    UAudioComponent* Component=NewObject<UAudioComponent>(GI);USoundClass* Original=NewObject<USoundClass>(GI);
    Component->SoundClassOverride=Original;Component->SetVolumeMultiplier(0.35f);
    Audio->RouteAudioComponent(Component,EStarshatterAudioChannel::Effects);
    USoundClass* Routed=Component->SoundClassOverride;
    TestTrue(TEXT("Category class preserves original class ancestry"),Routed && Routed!=Original && Routed->ParentClass==Original);
    TestEqual(TEXT("Routing preserves authored/fade volume multiplier"),Component->VolumeMultiplier,0.35f);
    Audio->RouteAudioComponent(Component,EStarshatterAudioChannel::Effects);
    TestTrue(TEXT("Repeated routing does not nest or duplicate classes"),Component->SoundClassOverride==Routed);
    Settings->SetEffectsVolume(0);Audio->ApplyRuntimeSettings(*Settings);
    TestEqual(TEXT("Effects mute is exact zero"),Audio->GetChannelGain(EStarshatterAudioChannel::Effects),0.f);
    TestEqual(TEXT("Changing effects preserves voice"),Audio->GetChannelGain(EStarshatterAudioChannel::Voice),0.8f);
    TestEqual(TEXT("Repeated application cannot compound component volume"),Component->VolumeMultiplier,0.35f);
    TestTrue(TEXT("Music files route to music"),SSWAudioRouting::InferChannel(TEXT("/Game/Audio/Music/Track.Track"))==EStarshatterAudioChannel::Music);
    TestTrue(TEXT("Radio files route to voice"),SSWAudioRouting::InferChannel(TEXT("/Game/Audio/Vox/M1.M1"))==EStarshatterAudioChannel::Voice);
    Audio->RouteAudioComponent(Component,EStarshatterAudioChannel::Voice);
    TestTrue(TEXT("Changing channel keeps original ancestor"),Component->SoundClassOverride->ParentClass==Original && Component->SoundClassOverride!=Routed);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMixerOptionsTest,
    "Starshatter.Audit.F09.AudioMixerOptions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAudioMixerOptionsTest::RunTest(const FString& Parameters)
{
    FAudioDeviceHandle Device;
    if (GEngine)
    {
        Device = GEngine->GetMainAudioDevice();
        if (!Device.IsValid())
            Device = GEngine->GetActiveAudioDevice();
    }
    if (!Device.IsValid())
    {
        AddInfo(TEXT("Mixer check requires a run with audio enabled."));
        return true;
    }

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* GI = NewObject<UGameInstance>();
    auto* Audio = NewObject<UStarshatterAudioSubsystem>(GI);
    auto* Settings = NewObject<UStarshatterAudioSettings>();
    AActor* Owner = World->SpawnActor<AActor>();
    USoundClass* Original = NewObject<USoundClass>(World);
    USoundClass* DefaultClass = GetDefault<UAudioSettings>()->GetDefaultSoundClass();
    TArray<USoundClass*> Classes;
    for (const auto Channel : {EStarshatterAudioChannel::Music, EStarshatterAudioChannel::Effects, EStarshatterAudioChannel::Voice})
    {
        UAudioComponent* Component = NewObject<UAudioComponent>(Owner);
        Component->SoundClassOverride = Original;
        Audio->RouteAudioComponent(Component, Channel);
        Classes.Add(Component->SoundClassOverride);
    }
    Classes.Add(DefaultClass);

    const auto CheckMixer = [&](float Master, float Music, float Effects, float Voice)
    {
        Settings->SetMasterVolume(Master);
        Settings->SetMusicVolume(Music);
        Settings->SetEffectsVolume(Effects);
        Settings->SetVoiceVolume(Voice);
        Audio->ApplyRuntimeSettings(*Settings);
        Device->Update(false);

        TArray<float> ActualVolumes;
        float ActualMaster = -1.f;
        FAudioThread::RunCommandOnAudioThread([&]()
        {
            ActualMaster = Device->GetTransientPrimaryVolume();
            for (USoundClass* Class : Classes)
            {
                const FSoundClassProperties* Properties = Device->GetSoundClassCurrentProperties(Class);
                ActualVolumes.Add(Properties ? Properties->Volume : -1.f);
            }
        });
        FAudioCommandFence Fence;
        Fence.BeginFence();
        Fence.Wait();

        if (TestEqual(TEXT("Four mixer class readings"), ActualVolumes.Num(), 4))
        {
            TestEqual(TEXT("Music mixer gain"), ActualVolumes[0], Music);
            TestEqual(TEXT("Effects mixer gain"), ActualVolumes[1], Effects);
            TestEqual(TEXT("Voice mixer gain"), ActualVolumes[2], Voice);
            const float DefaultGain = DefaultClass ? DefaultClass->Properties.Volume : 1.f;
            TestEqual(TEXT("Blueprint default mixer gain"), ActualVolumes[3], Effects * DefaultGain);
        }
        TestEqual(TEXT("Device master gain"), ActualMaster, Master);
    };

    const UAudioSettings* AudioSettings = GetDefault<UAudioSettings>();
    TestEqual(TEXT("Three distinct audio quality profiles"), AudioSettings->GetQualityLevelSettingsNum(), 3);
    for (int32 Quality = 0; Quality < AudioSettings->GetQualityLevelSettingsNum(); ++Quality)
    {
        Settings->SetSoundQuality(Quality);
        Audio->ApplyRuntimeSettings(*Settings);
        TestEqual(TEXT("Quality changes the audio device channel limit"), Device->GetMaxChannels(),
            AudioSettings->GetQualityLevelSettings(Quality).MaxChannels);
    }

    CheckMixer(0.4f, 0.25f, 0.5f, 0.75f);
    CheckMixer(0.f, 0.25f, 0.f, 0.75f);
    CheckMixer(1.f, 1.f, 1.f, 1.f);

    Audio->Deinitialize();
    World->DestroyWorld(false);
    return true;
}
#endif
