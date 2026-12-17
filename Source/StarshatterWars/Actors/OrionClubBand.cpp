#include "OrionOfficerQuarters.h"
#include "AfterglowDance.h"
#include "OrionDutyCrew.h"
#include "StarshatterAudioSettings.h"
#include "Animation/AnimSequence.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundAttenuation.h"
#include "TimerManager.h"

namespace OrionClub
{
    const FVector Marks[] = {{-950,260,18}, {-945,725,18}, {-750,490,18}};
    const TCHAR* Clips[] = {TEXT("Piano/AS_Piano_Stand"), TEXT("Drum/AS_Drum_V1"), TEXT("Singing/AS_Singing_V1")};
    const TCHAR* Players[] = {TEXT("Isaiah"), TEXT("Omari"), TEXT("Aera")};

    UStaticMeshComponent* Prop(USceneComponent& Parent, const TCHAR* Path, FVector Point,
        FVector Size = FVector::ZeroVector, FName Socket = NAME_None, FRotator Rotation = FRotator::ZeroRotator)
    {
        // Instrument pivots differ. Reverse the assets about their bounds centers, keeping
        // the keys and pedal on their marks. Hand props retain the socket orientation.
        if (Socket.IsNone() && FCString::Strstr(Path, TEXT("/KoTJ_MusicalInstruments/")))
            Rotation.Yaw += 180.;
        auto* Asset = LoadObject<UStaticMesh>(nullptr, Path);
        if (!Asset) return nullptr;
        auto* Part = NewObject<UStaticMeshComponent>(Parent.GetOwner());
        Parent.GetOwner()->AddInstanceComponent(Part);
        Part->SetupAttachment(&Parent, Socket);
        Part->SetMobility(EComponentMobility::Movable);
        Part->SetStaticMesh(Asset);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCanEverAffectNavigation(false);
        const auto Bounds = Asset->GetBounds();
        const FVector Scale = Size.IsZero() ? FVector::OneVector : Size / (2. * Bounds.BoxExtent);
        if (Socket.IsNone())
            Point -= Rotation.RotateVector((Bounds.Origin - FVector(0,0,Bounds.BoxExtent.Z)) * Scale);
        Part->SetRelativeTransform(FTransform(Rotation, Point, Scale));
        Part->RegisterComponent();
        return Part;
    }
}

void AOrionOfficerQuarters::InstallClubBand()
{
    if (BandTimer.IsValid()) return;
    if (GetWorld()->IsGameWorld() && GetNetMode() != NM_DedicatedServer)
    {
        TArray<FSoftObjectPath> Paths;
        const auto AddPackage = [&Paths](const FString& Package)
        {
            Paths.Emplace(Package + TEXT(".") + FPaths::GetCleanFilename(Package));
        };
        AddPackage(TEXT("/Game/Audio/Afterglow/QuantumFlash"));
        AddPackage(TEXT("/Game/KoTJ_MusicalInstruments/Meshes/SM_DrumSticks"));
        AddPackage(TEXT("/Game/Musician_Concert_Animation/Demo/Characters/Mannequins/Meshes/SKM_Manny_Simple"));
        for (int32 I = 0; I < 3; ++I)
        {
            const TCHAR* Performer = OrionClub::Players[I];
            Paths.Emplace(FString::Printf(TEXT("/Game/OrionWardrobe/Assembled/MH_OrionPilot_%s/BP_MH_OrionPilot_%s.BP_MH_OrionPilot_%s_C"),
                Performer, Performer, Performer));
            AddPackage(FString(TEXT("/Game/Musician_Concert_Animation/Animations/")) + OrionClub::Clips[I]);
        }
        BandAssets = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
    }
    auto& Root = *GetRootComponent();
    const TCHAR* Platform = TEXT("/Game/Models/Orion/CommonRooms/SM_OrionCommonRoomStage");
    if (auto* Stage = OrionClub::Prop(Root, Platform, {-870,490,0}, {470,785,18}))
        Stage->SetCollisionProfileName(TEXT("BlockAllDynamic"));
    const FVector Keys = OrionClub::Marks[0], Kit = OrionClub::Marks[1];
    OrionClub::Prop(Root, Platform, Keys, {37,65,44});
    OrionClub::Prop(Root, Platform, Kit, {36,36,43});
    for (double Side : {-1., 1.})
    {
        OrionClub::Prop(Root, Platform, Keys + FVector(49,Side*39,0), {27,5,73});
        OrionClub::Prop(Root, TEXT("/Game/KoTJ_MusicalInstruments/Meshes/SM_CrashCymbalStand"),
            Kit + FVector(47,Side*56,0));
        OrionClub::Prop(Root, TEXT("/Game/KoTJ_MusicalInstruments/Meshes/SM_Combo_Amplifier"),
            FVector(-694,490+Side*338,18));
    }
    OrionClub::Prop(Root, TEXT("/Game/KoTJ_MusicalInstruments/Meshes/SM_Synthesizer"), Keys + FVector(49,0,73));
    OrionClub::Prop(Root, TEXT("/Game/KoTJ_MusicalInstruments/Meshes/SM_KickDrum"), Kit + FVector(69,9,0));
    OrionClub::Prop(Root, TEXT("/Game/KoTJ_MusicalInstruments/Meshes/SM_KickDrumPedal"), Kit + FVector(40,9,0));
    const TCHAR* Cylinder = TEXT("/Engine/BasicShapes/Cylinder");
    OrionClub::Prop(Root, Cylinder, Kit + FVector(39,-12,0), {5,5,44});
    OrionClub::Prop(Root, Cylinder, Kit + FVector(39,-12,44), {34,34,13});
    GetWorldTimerManager().SetTimer(BandTimer, this, &AOrionOfficerQuarters::UpdateClubBand, .5f, true);
}

void AOrionOfficerQuarters::UpdateClubBand()
{
    const auto* PC = GetWorld()->GetFirstPlayerController();
    const auto* Camera = PC ? PC->PlayerCameraManager.Get() : nullptr;
    const FVector Local = Camera ? GetActorTransform().InverseTransformPosition(Camera->GetCameraLocation())
                                 : FVector(0,0,10000);
    if (IsHidden() || Local.Z < 0. || Local.Z > 345. || Local.Y < -110. || Local.Y > 1100. || FMath::Abs(Local.X) > 1200.)
    {
        StopClubBand();
        return;
    }
    const auto* Settings = UStarshatterAudioSettings::Get();
    const float Volume = Settings ? .55f * Settings->GetMusicVolume() * Settings->GetMasterVolume() : .45f;
    const double Now = GetWorld()->GetTimeSeconds();
    if (auto* Audio = ClubMusic.Get())
    {
        Audio->SetVolumeMultiplier(Volume);
        if (GetWorld()->AllowAudioPlayback() && !Audio->IsPlaying())
        {
            StopClubBand();
            NextPerformance = Now + 8.;
        }
        return;
    }
    if (Now < NextPerformance || (BandAssets && !BandAssets->HasLoadCompleted())) return;
    NextPerformance = Now + 20.;
    auto* Song = LoadObject<USoundWave>(nullptr, TEXT("/Game/Audio/Afterglow/QuantumFlash"));
    if (!Song) return;
    for (int32 I = 0; I < 3; ++I)
    {
        const FString Path = FString(TEXT("/Game/Musician_Concert_Animation/Animations/")) + OrionClub::Clips[I];
        auto* Clip = LoadObject<UAnimSequence>(nullptr, *Path);
        auto* Driver = Clip ? OrionDutyCrew::Staff(*GetRootComponent(), FTransform(OrionClub::Marks[I]),
            OrionClub::Players[I], TEXT("Musician_Concert_Animation")) : nullptr;
        if (!Driver) { StopClubBand(); return; }
        auto* Member = Driver->GetOwner();
        BandMembers[I] = Member;
        Driver->PlayAnimation(Clip, true);
        TInlineComponentArray<USkeletalMeshComponent*> Parts(Member);
        for (auto* Body : Parts)
        {
            if (Body->GetFName() != TEXT("Body")) continue;
            if (I == 2) UAfterglowDance::EquipMicrophone(Body);
            if (I == 1)
                for (const TCHAR* Hand : {TEXT("hand_l"), TEXT("hand_r")})
                    OrionClub::Prop(*Body, TEXT("/Game/KoTJ_MusicalInstruments/Meshes/SM_DrumSticks"),
                        {0,0,10}, FVector::ZeroVector, FName(Hand), FRotator(0,0,0));
        }
    }
    auto* Audio = NewObject<UAudioComponent>(this);
    AddInstanceComponent(Audio);
    Audio->bAutoActivate = false;
    Audio->SetupAttachment(GetRootComponent());
    Audio->SetRelativeLocation(OrionClub::Marks[2] + FVector(0,0,135));
    Audio->SetSound(Song);
    Audio->bOverrideAttenuation = true;
    auto& Falloff = Audio->AttenuationOverrides;
    Falloff.bAttenuate = true;
    Falloff.bSpatialize = false;
    Falloff.AttenuationShapeExtents = FVector(450., 0., 0.);
    Falloff.FalloffDistance = 900.f;
    Audio->SetVolumeMultiplier(Volume);
    Audio->RegisterComponent();
    ClubMusic = Audio;
    Audio->FadeIn(.35f);
}

void AOrionOfficerQuarters::StopClubBand()
{
    for (auto& Member : BandMembers)
    {
        if (Member.IsValid()) Member->Destroy();
        Member.Reset();
    }
    if (ClubMusic.IsValid())
    {
        ClubMusic->Stop();
        ClubMusic->DestroyComponent();
        ClubMusic.Reset();
    }
}
