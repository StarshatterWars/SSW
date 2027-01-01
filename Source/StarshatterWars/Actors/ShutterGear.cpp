#include "ShutterGear.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "Sound/SoundWave.h"
#include "UObject/ConstructorHelpers.h"

void FShutterGear::LoadInConstructor()
{
    if (IsRunningDedicatedServer()) return;
    static ConstructorHelpers::FObjectFinder<USoundWave> MotorUp(TEXT("/Game/VattalusAssets/Common/SoundEffects/S_ServoOpen1.S_ServoOpen1"));
    static ConstructorHelpers::FObjectFinder<USoundWave> MotorDown(TEXT("/Game/VattalusAssets/Common/SoundEffects/S_ServoClose1.S_ServoClose1"));
    static ConstructorHelpers::FObjectFinder<USoundWave> LatchUp(TEXT("/Game/VattalusAssets/Common/SoundEffects/S_LGear_Back_Open.S_LGear_Back_Open"));
    static ConstructorHelpers::FObjectFinder<USoundWave> LatchDown(TEXT("/Game/VattalusAssets/Common/SoundEffects/S_LGear_Back_Close.S_LGear_Back_Close"));
    Open = MotorUp.Object;
    Close = MotorDown.Object;
    OpenStop = LatchUp.Object;
    ClosedStop = LatchDown.Object;
}

void FShutterGear::Move(int32 Lane, double Opening, USceneComponent& Frame, const FVector& LocalCenter)
{
    FShutterMotionAudio& State = Lanes.FindOrAdd(Lane);
    const EShutterCue Cue = State.Advance(Opening);
    if (Cue == EShutterCue::Silent) return;
    UWorld* World = Frame.GetWorld();
    if (!World || !World->IsGameWorld() || !World->AllowAudioPlayback() || !Frame.IsRegistered()) return;
    USoundWave* Clip = Cue == EShutterCue::Open ? Open.Get() : Cue == EShutterCue::Close ? Close.Get() :
        Cue == EShutterCue::OpenStop ? OpenStop.Get() : ClosedStop.Get();
    if (!Clip) return;
    if (auto* Previous = State.Voice.Get()) Previous->Stop();
    auto* Sound = NewObject<UAudioComponent>(Frame.GetOwner());
    Sound->SetupAttachment(&Frame);
    Sound->SetRelativeLocation(LocalCenter);
    Sound->bAutoActivate = false;
    Sound->bAutoDestroy = true;
    Sound->bStopWhenOwnerDestroyed = true;
    Sound->bOverrideAttenuation = true;
    Sound->AttenuationOverrides.bSpatialize = true;
    Sound->AttenuationOverrides.bAttenuate = true;
    Sound->AttenuationOverrides.AttenuationShape = EAttenuationShape::Sphere;
    Sound->AttenuationOverrides.AttenuationShapeExtents.X = 800.f;
    Sound->AttenuationOverrides.FalloffDistance = 5500.f;
    Sound->SetSound(Clip);
    Sound->SetVolumeMultiplier(.45f);
    Sound->RegisterComponent();
    Sound->Play();
    State.Voice = Sound;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShutterGearTest,"Starshatter.Carriers.ShutterGear",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FShutterGearTest::RunTest(const FString&)
{
    FShutterMotionAudio A, B;
    using Cue = EShutterCue;
    TestTrue(TEXT("Parked"), A.Advance(0.) == Cue::Silent);
    TestTrue(TEXT("Start"), A.Advance(.1) == Cue::Open);
    TestTrue(TEXT("Same request"), A.Advance(.1) == Cue::Silent);
    TestTrue(TEXT("Continuing travel"), A.Advance(.6) == Cue::Silent);
    TestTrue(TEXT("Other lane"), B.Advance(.3) == Cue::Open);
    TestTrue(TEXT("Reverse"), A.Advance(.4) == Cue::Close);
    TestTrue(TEXT("Open again"), A.Advance(.5) == Cue::Open);
    TestTrue(TEXT("Open latch"), A.Advance(1.) == Cue::OpenStop);
    TestTrue(TEXT("Open parked"), A.Advance(1.) == Cue::Silent);
    TestTrue(TEXT("Start down"), A.Advance(.8) == Cue::Close);
    TestTrue(TEXT("Close latch"), A.Advance(0.) == Cue::ClosedStop);
    TestTrue(TEXT("Closed parked"), A.Advance(-.01) == Cue::Silent);
    return true;
}
#endif
