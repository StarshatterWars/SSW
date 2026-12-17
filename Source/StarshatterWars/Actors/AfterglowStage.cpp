#include "AfterglowStage.h"
#include "AfterglowDance.h"
#include "Algo/BinarySearch.h"
#include "Components/AudioComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundAttenuation.h"
#include "StarshatterAudioSettings.h"
#include "TimerManager.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"

namespace
{
struct FSingerCue
{
    float Start;
    float End;
    bool bHarmony;
    bool bRounded;
    bool bClosed;
};

using FAfterglowParts = TArray<TArray<FSingerCue>>;
const FAfterglowParts& AfterglowCues()
{
    static const FAfterglowParts Cues = []()
    {
        FAfterglowParts Result;
        Result.SetNum(4);
        FString Text;
        TArray<TSharedPtr<FJsonValue>> Rows;
        const TArray<FString> Members = {TEXT("Lola"),TEXT("Mina"),TEXT("Ryu"),TEXT("Sun")};
        if (FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("GameData/Lore/Afterglow.json"))) &&
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Rows))
        {
            for (const auto& Value : Rows)
            {
                const auto& Row = Value->AsObject();
                if (!Row) continue;
                const FString Syllable = Row->GetStringField(TEXT("syllable")).ToLower();
                const int32 Slot = Members.IndexOfByKey(Row->GetStringField(TEXT("singer")));
                if (Slot == INDEX_NONE) continue;
                FString Role;
                Row->TryGetStringField(TEXT("role"),Role);
                Result[Slot].Add(FSingerCue{float(Row->GetNumberField(TEXT("start"))),float(Row->GetNumberField(TEXT("end"))),
                    Role == TEXT("harmony"),
                    Syllable.Contains(TEXT("o")) || Syllable.Contains(TEXT("u")),
                    Syllable.StartsWith(TEXT("b")) || Syllable.StartsWith(TEXT("p")) || Syllable.StartsWith(TEXT("m"))});
            }
        }
        return Result;
    }();
    return Cues;
}
}

int32 UAfterglowStage::CueCount()
{
    int32 Count = 0;
    for (const auto& Part : AfterglowCues()) Count += Part.Num();
    return Count;
}

TArray<FSoftObjectPath> UAfterglowStage::PerformanceAssets()
{
    TArray<FSoftObjectPath> Paths;
    for (const TCHAR* Path : {
        TEXT("/Game/KPOP_Lola/Mesh/SK_LOLA_PERFORMANCE"),
        TEXT("/Game/KPOP_Mina/Mesh/SK_MINA_PERFORMANCE_01_no_bones_in_skirt"),
        TEXT("/Game/KPOP_RYU/Mesh/SK_RYU_PERFORMANCE"),
        TEXT("/Game/KPOP_Sun/Mesh/SK_Sun_PERFORMANCE_jacket_on"),
        TEXT("/Game/Audio/Afterglow/LeaveALightOn")})
    {
        const FString Package(Path);
        Paths.Emplace(Package + TEXT(".") + FPaths::GetCleanFilename(Package));
    }
    return Paths;
}

void UAfterglowStage::SetStage(const FVector& Top)
{
    StageTop = Top;
    // Loading a room must not start the music. Only CheckAudience may do that.
    WarmPerformance = UAssetManager::GetStreamableManager().RequestAsyncLoad(PerformanceAssets());
    BuildBackdrop();
    GetWorld()->GetTimerManager().SetTimer(Proximity,this,&UAfterglowStage::CheckAudience,.5f,true,.15f);
}

void UAfterglowStage::BuildBackdrop()
{
    auto* Cube = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto* Material = LoadObject<UMaterialInterface>(nullptr,TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
    if (!Cube || !Material || !Bands.IsEmpty()) return;
    // Use one batch per finish and six shared phases for the paired LED columns.
    TArray<UInstancedStaticMeshComponent*> Batches;
    const FLinearColor Finishes[] = {{.007f,.009f,.023f},{.015f,.021f,.047f},{.048f,.067f,.102f},{.1f,1.f,2.f},{.42f,.21f,.7f}};
    for (int32 I=0; I<11; ++I)
    {
        auto* Batch = NewObject<UInstancedStaticMeshComponent>(GetOwner());
        GetOwner()->AddInstanceComponent(Batch);
        Batch->SetupAttachment(GetOwner()->GetRootComponent());
        Batch->SetRelativeLocation(StageTop);
        Batch->SetStaticMesh(Cube);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetCanEverAffectNavigation(false);
        Batch->SetCastShadow(false);
        Batch->SetCullDistances(1400,1800);
        auto* Finish = UMaterialInstanceDynamic::Create(Material,Batch);
        if (I<5) Finish->SetVectorParameterValue(TEXT("Color"),Finishes[I]);
        else Bands.Add(Finish);
        Batch->SetMaterial(0,Finish);
        Batches.Add(Batch);
    }
    auto Panel = [&](int32 Group,double X,double Y,double Z,double W,double D,double H,double Tilt=0.)
    {
        Batches[Group]->AddInstance(FTransform(FRotator(Tilt,0.,0.),FVector(X,Y,Z),FVector(W,D,H)*.01));
    };
    Panel(0,0,65,93,398,3,186);
    for (int32 I=-13; I<=13; ++I)
    {
        Panel(1,I*14.65,62,93,14.1,3,186);
        for (int32 Side : {-1,1})
            Panel(5+(I+15+Side*2)%6,I*14.65,59,93+Side*(44+12*FMath::Cos(I*.63)),1.5,2,34+21*FMath::Cos(I*.63));
    }
    for (int32 Side : {-1,1})
    {
        for (int32 J=0; J<3; ++J)
        {
            Panel(2,Side*(121+17*J),55,93,5,5,190,Side*20.);
            Panel(3,Side*(121+17*J),51,93,1.3,1,190,Side*20.);
        }
    }
    for (double Z : {5.,9.,177.,181.}) Panel(4,0,57,Z,395,1,.8);
    SetBandColors(0,0,0);
    for (auto* Batch : Batches) Batch->RegisterComponent();
}

void UAfterglowStage::SetBandColors(float Time,float Beat,float Chorus)
{
    for (int32 I=0; I<Bands.Num(); ++I)
    {
        const float Phase=I*(PI/3.f);
        const float Hue=.5f+.5f*FMath::Sin(Phase+Time*PI*.25f);
        const float Wave=.5f+.5f*FMath::Cos(Phase-Time*PI);
        const float Power=(.16f+1.1f*Wave*Wave*Wave*Wave)*(.7f+.3f*Beat+.28f*Chorus);
        const FLinearColor Tint=FMath::Lerp(FLinearColor(.04f,.42f,1.6f),FLinearColor(1.65f,.035f,.44f),Hue);
        Bands[I]->SetVectorParameterValue(TEXT("Color"),Tint*Power);
    }
}

namespace
{
    bool AtClub(const USceneComponent* Root, const FVector& Stage, double Radius)
    {
        const auto* PC = Root->GetWorld()->GetFirstPlayerController();
        const auto* Camera = PC ? PC->PlayerCameraManager.Get() : nullptr;
        if (!Camera || Root->GetOwner()->IsHidden()) return false;
        const FVector Eye = Root->GetComponentTransform().InverseTransformPosition(Camera->GetCameraLocation());
        // Main O-Club bounds in its own frame, plus the short entrance recess.
        // The stage backs onto another compartment well inside the sound radius.
        const bool bInside = Eye.X >= -442. && Eye.X <= 442. && Eye.Y >= -430. && Eye.Y <= 954.;
        const bool bEntrance = Eye.X >= -620. && Eye.X < -442. && FMath::Abs(Eye.Y - 500.) <= 140.;
        return (bInside || bEntrance) && Eye.Z >= 0. && Eye.Z < 345.
            && FVector::DistSquared2D(Eye, Stage) < Radius * Radius;
    }
}

void UAfterglowStage::CheckAudience()
{
    if (!AtClub(GetOwner()->GetRootComponent(), StageTop, 1250.))
    {
        if (Pending || Song || CastMembers.Num()) Leave();
        bPlayed = false;
        return;
    }
    if (Song)
    {
        if (!Song->IsPlaying()) { Leave(); return; }
        if (const auto* Settings = UStarshatterAudioSettings::Get())
            Song->SetVolumeMultiplier(.66f * Settings->GetMusicVolume() * Settings->GetMasterVolume());
    }
    if (bPlayed || Pending || !AtClub(GetOwner()->GetRootComponent(), StageTop, 1100.)) return;
    bPlayed = true;
    Pending = UAssetManager::GetStreamableManager().RequestAsyncLoad(PerformanceAssets(),
        FStreamableDelegate::CreateUObject(this,&UAfterglowStage::Perform));
}

void UAfterglowStage::Perform()
{
    if (Song || !CastMembers.IsEmpty()) return;
    // A stream request may finish after the listener walks away.
    if (!AtClub(GetOwner()->GetRootComponent(), StageTop, 1250.)) { Leave(); bPlayed = false; return; }
    const auto Assets = PerformanceAssets();
    auto* Wave = Cast<USoundWave>(Assets.Last().ResolveObject());
    if (!Wave || GetOwner()->IsHidden() || CueCount()==0) { Leave(); return; }
    for (int32 I=0; I<4; ++I)
    {
        auto* Mesh = Cast<USkeletalMesh>(Assets[I].ResolveObject());
        if (!Mesh) { Leave(); return; }
        auto* Member = NewObject<USkeletalMeshComponent>(GetOwner());
        Member->SetupAttachment(GetOwner()->GetRootComponent());
        Member->SetSkeletalMeshAsset(Mesh);
        Member->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Member->SetCastShadow(false);
        Member->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
        Member->SetRelativeLocation(StageTop + UAfterglowDance::StagePosition(0.f,I));
        Member->SetRelativeRotation(FRotator(0,180,0));
        Member->RegisterComponent();
        Member->SetAnimInstanceClass(UAfterglowDance::StaticClass());
        CastMembers.Add(Member);
        auto* Dance=Cast<UAfterglowDance>(Member->GetAnimInstance());
        if (!Dance) { Leave(); return; }
        Dance->SingerIndex=I;
        if (I==0) UAfterglowDance::EquipMicrophone(Member);
    }
    for (int32 I=0; I<3; ++I)
    {
        auto* Spot = NewObject<USpotLightComponent>(GetOwner());
        Spot->SetupAttachment(GetOwner()->GetRootComponent());
        Spot->SetMobility(EComponentMobility::Movable);
        Spot->SetRelativeLocation(StageTop + FVector((I-1)*118., I==1 ? -210. : 68., 233.));
        Spot->SetIntensity(0.f);
        Spot->SetAttenuationRadius(420.f);
        Spot->SetInnerConeAngle(I==1 ? 17.f : 12.f);
        Spot->SetOuterConeAngle(I==1 ? 34.f : 27.f);
        Spot->SetCastShadows(false);
        Spot->RegisterComponent();
        StageLights.Add(Spot);
    }
    Song = NewObject<UAudioComponent>(GetOwner());
    Song->bAutoActivate=false;
    Song->SetupAttachment(GetOwner()->GetRootComponent());
    Song->SetRelativeLocation(StageTop+FVector(0,0,140));
    Song->SetSound(Wave);
    // Keep the stereo mix. Let the audio mixer fade continuously between audience checks.
    Song->bOverrideAttenuation = true;
    auto& Falloff = Song->AttenuationOverrides;
    Falloff.bAttenuate = true;
    Falloff.bSpatialize = false;
    Falloff.AttenuationShapeExtents = FVector(450., 0., 0.);
    Falloff.FalloffDistance = 650.f;
    Song->RegisterComponent();
    Song->OnAudioPlaybackPercentNative.AddUObject(this,&UAfterglowStage::OnAudio);
    const auto* Settings=UStarshatterAudioSettings::Get();
    Song->SetVolumeMultiplier(Settings ? .66f*Settings->GetMusicVolume()*Settings->GetMasterVolume() : .5f);
    Song->FadeIn(.3f);
}

void UAfterglowStage::OnAudio(const UAudioComponent* Source,const USoundWave* Wave,float Percent)
{
    if (!Wave || Source!=Song || CastMembers.Num()!=4) return;
    const float T=Wave->Duration*Percent;
    if (T==LastFrame) return;
    for (USkeletalMeshComponent* Performer : CastMembers)
        if (Performer)
            if (auto* Dance=Cast<UAfterglowDance>(Performer->GetAnimInstance())) Dance->SongTime=T;
    if (T>=LastFrame && T-LastFrame<.025f) return;
    LastFrame=T;
    const auto& Parts=AfterglowCues();
    // Half-second beats. Ease through the downbeat and both eight-line choruses.
    const float Chorus = FMath::Max(FMath::SmoothStep(35.f,37.f,T)-FMath::SmoothStep(67.f,69.f,T),
        FMath::SmoothStep(83.f,85.f,T)-FMath::SmoothStep(115.f,117.f,T));
    const float Beat = .5f + .5f*FMath::Cos(4.f*PI*T);
    SetBandColors(T,Beat,Chorus);
    const float Fade = FMath::SmoothStep(0.f,1.f,T)*(1.f-FMath::SmoothStep(121.f,124.f,T));
    for (int32 I=0; I<StageLights.Num(); ++I)
    {
        auto* Spot = StageLights[I].Get();
        const bool Key = I==1;
        const float Side = float(I-1);
        const float Phase = PI*T*.25f+Side*.85f;
        const float Sweep = FMath::Sin(Phase)*(38.f+32.f*Chorus);
        const FVector Aim = StageTop + FVector(Key ? 16.f*FMath::Sin(Phase) : Sweep+Side*31.f,0.,Key ? 132. : 103.);
        Spot->SetRelativeRotation((Aim-Spot->GetRelativeLocation()).Rotation());
        const FLinearColor Rim = FMath::Lerp(FLinearColor(.045f,.36f,1.f),FLinearColor(.85f,.07f,.47f),.5f+.5f*FMath::Sin(Phase*.5f+Side));
        Spot->SetLightColor(Key ? FLinearColor(1.f,.82f,.71f) : FMath::Lerp(Rim,FLinearColor(1.f,.42f,.09f),.38f*Chorus*Beat));
        Spot->SetIntensity(.055f*Fade*(Key ? 1020.f+90.f*Chorus : 740.f+620.f*Chorus+Beat*(200.f+490.f*Chorus)));
    }
    for (int32 I=0;I<4;++I)
    {
        auto* Member=CastMembers[I].Get();
        if (!Member || !Member->WasRecentlyRendered(.25f)) continue;

        const auto& Cues=Parts[I];
        const int32 Index=Algo::UpperBoundBy(Cues,T,&FSingerCue::Start)-1;
        const FSingerCue* Cue=Cues.IsValidIndex(Index) && Cues[Index].End>T ? &Cues[Index] : nullptr;
        const bool Lead=Cue && !Cue->bHarmony;
        const float Attack=Cue ? FMath::Clamp((T-Cue->Start-(Cue->bClosed?.045f:0.f))/.064f,0.f,1.f) : 0.f;
        const float Open=Cue ? (Lead ? 1.f : .81f)*Attack*FMath::Clamp((Cue->End-T)/.09f,0.f,1.f) : 0.f;
        const float BlinkCycle=FMath::Fmod(T+.87f*I+.21f*FMath::Sin(T*.75f+I),3.35f+I*.31f);
        const float Blink=FMath::SmoothStep(1.51f,1.59f,BlinkCycle)*(1.f-FMath::SmoothStep(1.60f,1.73f,BlinkCycle));
        Member->SetMorphTarget(TEXT("jawOpen"),Open*(.42f+.10f*FMath::Sin(18*T)));
        Member->SetMorphTarget(TEXT("mouthFunnel"),Cue && Cue->bRounded ? Open*.42f:0.f);
        Member->SetMorphTarget(TEXT("eyeBlinkLeft"),Blink);
        Member->SetMorphTarget(TEXT("eyeBlinkRight"),Blink);
        Member->SetMorphTarget(TEXT("mouthSmileLeft"),Lead?.14f:.24f);
        Member->SetMorphTarget(TEXT("mouthSmileRight"),Lead?.14f:.24f);
        Member->SetRelativeLocation(StageTop + UAfterglowDance::StagePosition(T,I));
        const double Facing = 2.5*FMath::Sin(T*1.36+I*.95)+1.3*FMath::Sin(T*.69+I);
        Member->SetRelativeRotation(FRotator(0.,180.+Facing,0.));
    }
}

void UAfterglowStage::Leave()
{
    if (Pending) { Pending->CancelHandle(); Pending.Reset(); }
    if (Song) { Song->OnAudioPlaybackPercentNative.RemoveAll(this); Song->Stop(); Song->DestroyComponent(); Song=nullptr; }
    if (!CastMembers.IsEmpty() && CastMembers[0])
    {
        TArray<USceneComponent*> Props;
        CastMembers[0]->GetChildrenComponents(false,Props);
        for (auto* Prop : Props) if (Prop && Prop->ComponentHasTag(TEXT("AfterglowMic"))) Prop->DestroyComponent();
    }
    for (const auto& Member : CastMembers) if (Member) Member->DestroyComponent();
    CastMembers.Reset();
    for (const auto& Spot : StageLights) if (Spot) Spot->DestroyComponent();
    StageLights.Reset();
    SetBandColors(0,0,0);
    LastFrame=-1.f;
}

void UAfterglowStage::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorld()->GetTimerManager().ClearTimer(Proximity);
    WarmPerformance.Reset();
    Leave();
    Super::EndPlay(Reason);
}

