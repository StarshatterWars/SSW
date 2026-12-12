#include "AudioRouting.h"
#include "StarshatterAudioSubsystem.h"
#include "Components/AudioComponent.h"
#include "Kismet/GameplayStatics.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Sound/SoundBase.h"

USoundBase* SSWAudioRouting::LoadAsset(const FString& Reference, bool bOptional)
{
    if (Reference.IsEmpty() || IsRunningDedicatedServer()) return nullptr;

    FString Path = Reference.TrimStartAndEnd();
    Path.ReplaceInline(TEXT("\\"), TEXT("/"));
    const FString Extension = FPaths::GetExtension(Path);
    if (Extension.Equals(TEXT("wav"), ESearchCase::IgnoreCase) ||
        Extension.Equals(TEXT("ogg"), ESearchCase::IgnoreCase))
        Path = FPaths::ChangeExtension(Path, TEXT(""));

    const auto Load = [](const FString& Package)
    {
        const FString ObjectPath = Package.Contains(TEXT(".")) ? Package :
            Package + TEXT(".") + FPaths::GetCleanFilename(Package);
        return LoadObject<USoundBase>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    };

    if (Path.StartsWith(TEXT("/")))
    {
        if (FPackageName::IsValidLongPackageName(FPackageName::ObjectPathToPackageName(Path)))
            if (USoundBase* Sound = Load(Path)) return Sound;
    }
    else
    {
        const FString Name = FPaths::GetCleanFilename(Path);
        if (Path.StartsWith(TEXT("Awards/"), ESearchCase::IgnoreCase))
            if (USoundBase* Sound = Load(TEXT("/Game/Audio/Ranks/") + Name)) return Sound;
        if (Name.StartsWith(TEXT("Train-"), ESearchCase::IgnoreCase))
            if (USoundBase* Sound = Load(TEXT("/Game/Audio/Vox/Train/") + Name)) return Sound;
        if (Path.Contains(TEXT("/")))
            if (USoundBase* Sound = Load(TEXT("/Game/Audio/") + Path)) return Sound;
        if (USoundBase* Sound = Load(TEXT("/Game/Audio/Sounds/") + Name)) return Sound;

        FARFilter Filter;
        Filter.PackagePaths.Add(TEXT("/Game/Audio"));
        Filter.ClassPaths.Add(USoundBase::StaticClass()->GetClassPathName());
        Filter.bRecursivePaths = Filter.bRecursiveClasses = true;
        TArray<FAssetData> Matches;
        FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssets(Filter, Matches);
        const FName Key(*Name);
        Matches.RemoveAll([Key](const FAssetData& Asset) { return Asset.AssetName != Key; });
        if (Matches.Num() == 1)
            if (auto* Sound = Cast<USoundBase>(Matches[0].GetAsset())) return Sound;
    }

    if (!bOptional) UE_LOG(LogTemp, Warning, TEXT("[Audio] Unreal sound asset missing or ambiguous: %s"), *Reference);
    return nullptr;
}

float SSWAudioRouting::VolumeMultiplier(long Centibels)
{
    return FMath::Clamp(FMath::Pow(10.f, static_cast<float>(Centibels) / 2000.f), 0.f, 10.f);
}
EStarshatterAudioChannel SSWAudioRouting::InferChannel(const FString& Path)
{
    if(Path.Contains(TEXT("/Music/")))return EStarshatterAudioChannel::Music;
    if(Path.Contains(TEXT("/Vox/")) || Path.Contains(TEXT("/Ranks/")) || Path.Contains(TEXT("/Awards/Rank")))return EStarshatterAudioChannel::Voice;
    return EStarshatterAudioChannel::Effects;
}
void SSWAudioRouting::Route(UAudioComponent* Component,EStarshatterAudioChannel Channel)
{
    if(Component)if(auto* Audio=UStarshatterAudioSubsystem::Get(Component))Audio->RouteAudioComponent(Component,Channel);
}
UAudioComponent* SSWAudioRouting::Play2D(const UObject* Context,USoundBase* Sound,EStarshatterAudioChannel Channel,float Volume,bool AutoDestroy)
{
    if(!Context || !Sound)return nullptr;
    UAudioComponent* Component=UGameplayStatics::CreateSound2D(Context,Sound,Volume,1.f,0.f,nullptr,false,AutoDestroy);
    if(Component){Route(Component,Channel);Component->Play();}
    return Component;
}
